#include "framefileio.h"

#include <cmath>
#include <QMessageBox>
#include <QProgressDialog>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>
#include <QSettings>
#include <iostream>
#include <memory>
#include "pcaplite.h"

#include "utility.h"
#include "blfhandler.h"

// MDF4 support needs the mdflib submodule, see mdf4.pri
#ifdef MDF4_SUPPORT
#include <QDir>
#include <QRandomGenerator>
#include <QTimeZone>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>
#include <mdf/canmessage.h>
#include <mdf/mdffactory.h>
#include <mdf/mdfwriter.h>
#include <mdf/mdfreader.h>
#include <mdf/mdffile.h>
#include <mdf/mdflogstream.h>
#include <mdf/ifilehistory.h>
#include <mdf/iheader.h>
#include <mdf/imdftimestamp.h>
#include <mdf/idatagroup.h>
#include <mdf/ichannel.h>
#include <mdf/ichannelconversion.h>
#include <mdf/ichannelgroup.h>
#include <mdf/ichannelobserver.h>
#include <mdf/isampleobserver.h>
#include <zlib.h>
#endif

QFile FrameFileIO::continuousFile;

/* Safe token accessors for the text based log parsers. Log files come from other tools and from
 * hand editing, so a truncated or mangled line must never index past the end of a token list.
 * These return an empty value instead, which every caller already treats as a zero / empty field
 * (the resulting frame is nonsense but the program stays up and the parser resynchronises on the
 * next line). Always use these rather than indexing a split() result directly. */
static QByteArray tok(const QList<QByteArray> &list, int idx)
{
    return (idx >= 0 && idx < list.count()) ? list.at(idx) : QByteArray();
}

static QString tok(const QStringList &list, int idx)
{
    return (idx >= 0 && idx < list.count()) ? list.at(idx) : QString();
}

//the safe version of tokAt(tokens, idx, chr) - can't run off either end
static char tokAt(const QList<QByteArray> &list, int idx, int chr)
{
    const QByteArray t = tok(list, idx);
    return (chr >= 0 && chr < t.length()) ? t.at(chr) : '\0';
}


struct TeslaAPCANRecord
{
    #pragma pack(push, 1)
    int64_t sec;
    int32_t nano;
    int32_t padding1;
    uint16_t id;
    uint8_t ctr;
    uint8_t data[8];
    uint8_t padding2;
    #pragma pack(pop)
};

FrameFileIO::FrameFileIO()
{
}

bool FrameFileIO::saveFrameFile(QString &fileName, const QVector<CANFrame>* frameCache)
{
    QString filename;
    QFileDialog dialog(qApp->activeWindow());
    QSettings settings;
    bool result = false;

    QStringList filters;
    filters.append(QString(tr("GVRET Logs (*.csv *.CSV)")));
    filters.append(QString(tr("CRTD Logs (*.crt *.crtd *.CRT *.CRTD)")));
    filters.append(QString(tr("Generic ID/Data CSV (*.csv *.CSV)")));
    filters.append(QString(tr("BusMaster Log (*.log *.LOG)")));
    filters.append(QString(tr("Microchip Log (*.can *.CAN *.log *.LOG)")));
    filters.append(QString(tr("Vector Trace Files (*.trace *.TRACE)")));
    filters.append(QString(tr("IXXAT MiniLog (*.csv *.CSV)")));
    filters.append(QString(tr("CAN-DO Log (*.can *.avc *.evc *.qcc *.CAN *.AVC *.EVC *.QCC)")));
    filters.append(QString(tr("Vehicle Spy (*.csv *.CSV)")));
    filters.append(QString(tr("Candump/Kayak (*.log)")));
    filters.append(QString(tr("Cabana Log (*.csv *.CSV)")));
    filters.append(QString(tr("CANalyzer Ascii Log (*.asc *.ASC)")));
    filters.append(QString(tr("CARBUS Analyzer (*.trc *.TRC)")));
    filters.append(QString(tr("PCAN Viewer Version 2.1 (*.trc *.TRC)")));
    filters.append(QString(tr("PCAN Viewer Version 3.0 (*.trc *.TRC)")));
#ifdef MDF4_SUPPORT
    filters.append(QString(tr("ASAM MDF4 (*.mf4 *.MF4)")));
#endif

    dialog.setDirectory(settings.value("FileIO/LoadSaveDirectory", dialog.directory().path()).toString());
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilters(filters);
    dialog.setViewMode(QFileDialog::Detail);
    dialog.setAcceptMode(QFileDialog::AcceptSave);

    if (dialog.exec() == QDialog::Accepted)
    {
        filename = dialog.selectedFiles()[0];

        QProgressDialog progress(qApp->activeWindow());
        progress.setWindowModality(Qt::WindowModal);
        progress.setLabelText("Saving file...");
        progress.setCancelButton(nullptr);
        progress.setRange(0,0);
        progress.setMinimumDuration(0);
        progress.show();

        qApp->processEvents();

        if (dialog.selectedNameFilter() == filters[0])
        {
            if (!filename.contains('.')) filename += ".csv";
            result = saveNativeCSVFile(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[1])
        {
            if (!filename.contains('.')) filename += ".txt";
            result = saveCRTDFile(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[2])
        {
            if (!filename.contains('.')) filename += ".csv";
            result = saveGenericCSVFile(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[3])
        {
            if (!filename.contains('.')) filename += ".log";
            result = saveLogFile(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[4])
        {
            if (!filename.contains('.')) filename += ".log";
            result = saveMicrochipFile(filename, frameCache);
        }

        if (dialog.selectedNameFilter() == filters[5])
        {
            if (!filename.contains('.')) filename += ".trace";
            result = saveTraceFile(filename, frameCache);
        }

        if (dialog.selectedNameFilter() == filters[6])
        {
            if (!filename.contains('.')) filename += ".csv";
            result = saveIXXATFile(filename, frameCache);
        }

        if (dialog.selectedNameFilter() == filters[7])
        {
            if (!filename.contains('.')) filename += ".can";
            result = saveCANDOFile(filename, frameCache);
        }

        if (dialog.selectedNameFilter() == filters[8])
        {
            if (!filename.contains('.')) filename += ".csv";
            result = saveVehicleSpyFile(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[9])
        {
            if (!filename.contains('.')) filename += ".log";
            result = saveCanDumpFile(filename,frameCache);
        }
        if (dialog.selectedNameFilter() == filters[10])
        {
            if (!filename.contains('.')) filename += ".csv";
            result = saveCabanaFile(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[11])
        {
            if (!filename.contains('.')) filename += ".asc";
            result = saveCanalyzerASC(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[12])
        {
            if (!filename.contains('.')) filename += ".trc";
            result = saveCARBUSAnalzyer(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[13])
        {
            if (!filename.contains('.')) filename += ".trc";
            result = savePCANFile21(filename, frameCache);
        }
        if (dialog.selectedNameFilter() == filters[14])
        {
            if (!filename.contains('.')) filename += ".trc";
            result = savePCANFile30(filename, frameCache);
        }
#ifdef MDF4_SUPPORT
        if (dialog.selectedNameFilter() == filters[15])
        {
            if (!filename.contains('.')) filename += ".mf4";
            result = saveMDF4File(filename, frameCache);
        }
#endif

        progress.cancel();

        if (result)
        {
            QStringList fileList = filename.split('/');
            fileName = fileList[fileList.length() - 1];
            settings.setValue("FileIO/LoadSaveDirectory", dialog.directory().path());
            return true;
        }

        //the user picked a file and we did not write it, don't let that pass silently
        QMessageBox msgBox;
        msgBox.setText("File save failed. The file was not written.");
        msgBox.exec();
        return false;
    }
    return false;
}

bool FrameFileIO::loadFrameFile(QString &fileName, QVector<CANFrame>* frameCache)
{
    QString filename;
    QFileDialog dialog;
    QSettings settings;
    bool result = false;

    QStringList filters;
    filters.append(QString(tr("Autodetect File Type (*.*)")));
    filters.append(QString(tr("GVRET Logs (*.csv *.CSV)")));
    filters.append(QString(tr("CRTD Logs (*.crt *.crtd *.CRT *.CRTD)")));
    filters.append(QString(tr("BusMaster Log (*.log *.LOG)")));
    filters.append(QString(tr("Microchip Log (*.can *.CAN *.log *.LOG)")));
    filters.append(QString(tr("Vector trace files (*.trace *.TRACE)")));
    filters.append(QString(tr("IXXAT MiniLog (*.csv *.CSV)")));
    filters.append(QString(tr("CAN-DO Log (*.avc *.can *.evc *.qcc *.AVC *.CAN *.EVC *.QCC)")));
    filters.append(QString(tr("Vehicle Spy (*.csv *.CSV)")));
    filters.append(QString(tr("Candump/Kayak (*.log *.LOG)")));
    filters.append(QString(tr("CANDump Lawicel (*.txt *.TXT *.LOG *.log)")));
    filters.append(QString(tr("PCAN Viewer (*.trc *.TRC)")));
    filters.append(QString(tr("Kvaser Log Decimal (*.txt *.TXT)")));
    filters.append(QString(tr("Kvaser Log Hex (*.txt *.TXT)")));
    filters.append(QString(tr("CANalyzer Ascii Log (*.asc *.ASC)")));
    filters.append(QString(tr("CANalyzer Binary Log Files (*.blf *.BLF)")));
    filters.append(QString(tr("CARBUS Analyzer Trace Files (*.trc *.TRC)")));
    filters.append(QString(tr("CANHacker Trace Files (*.trc *.TRC)")));
    filters.append(QString(tr("Generic ID/Data CSV (*.csv *.CSV)")));
    filters.append(QString(tr("Cabana Log (*.csv *.CSV)")));
    filters.append(QString(tr("CANOpen Magic (*.csv *.CSV)")));
    filters.append(QString(tr("Tesla Autopilot Snapshot (*.CAN *.can)")));
    filters.append(QString(tr("CLX000 (*.txt *.TXT)")));
    filters.append(QString(tr("CANServer Binary Log (*.log *.LOG)")));
    filters.append(QString(tr("Wireshark (*.pcap *.PCAP *.pcapng *.PCAPNG)")));
    filters.append(QString(tr("Wireshark SocketCAN (*.pcap *.PCAP")));
#ifdef MDF4_SUPPORT
    filters.append(QString(tr("ASAM MDF4 (*.mf4 *.MF4)")));
#endif

    dialog.setDirectory(settings.value("FileIO/LoadSaveDirectory", dialog.directory().path()).toString());
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters(filters);
    dialog.setViewMode(QFileDialog::Detail);

    if (dialog.exec() == QDialog::Accepted)
    {
        filename = dialog.selectedFiles()[0];
        QString selectedNameFilter = dialog.selectedNameFilter();

        QProgressDialog progress(qApp->activeWindow());
        progress.setWindowModality(Qt::WindowModal);
        progress.setLabelText("Loading file...");
        progress.setCancelButton(nullptr);
        progress.setRange(0,0);
        progress.setMinimumDuration(0);
        progress.show();

        qApp->processEvents();

        if (selectedNameFilter == filters[0]) result = autoDetectLoadFile(filename, frameCache);
        if (selectedNameFilter == filters[1]) result = loadNativeCSVFile(filename, frameCache);
        if (selectedNameFilter == filters[2]) result = loadCRTDFile(filename, frameCache);
        if (selectedNameFilter == filters[3]) result = loadLogFile(filename, frameCache);
        if (selectedNameFilter == filters[4]) result = loadMicrochipFile(filename, frameCache);
        if (selectedNameFilter == filters[5]) result = loadTraceFile(filename, frameCache);
        if (selectedNameFilter == filters[6]) result = loadIXXATFile(filename, frameCache);
        if (selectedNameFilter == filters[7]) result = loadCANDOFile(filename, frameCache);
        if (selectedNameFilter == filters[8]) result = loadVehicleSpyFile(filename, frameCache);
        if (selectedNameFilter == filters[9]) result = loadCanDumpFile(filename, frameCache);
        if (selectedNameFilter == filters[10]) result = loadLawicelFile(filename, frameCache);
        if (selectedNameFilter == filters[11]) result = loadPCANFile(filename, frameCache);
        if (selectedNameFilter == filters[12]) result = loadKvaserFile(filename, frameCache, false);
        if (selectedNameFilter == filters[13]) result = loadKvaserFile(filename, frameCache, true);
        if (selectedNameFilter == filters[14]) result = loadCanalyzerASC(filename, frameCache);
        if (selectedNameFilter == filters[15]) result = loadCanalyzerBLF(filename, frameCache);
        if (selectedNameFilter == filters[16]) result = loadCARBUSAnalyzerFile(filename, frameCache);
        if (selectedNameFilter == filters[17]) result = loadCANHackerFile(filename, frameCache);
        if (selectedNameFilter == filters[18]) result = loadGenericCSVFile(filename, frameCache);
        if (selectedNameFilter == filters[19]) result = loadCabanaFile(filename, frameCache);
        if (selectedNameFilter == filters[20]) result = loadCANOpenFile(filename, frameCache);
        if (selectedNameFilter == filters[21]) result = loadTeslaAPFile(filename, frameCache);
        if (selectedNameFilter == filters[22]) result = loadCLX000File(filename, frameCache);
        if (selectedNameFilter == filters[23]) result = loadCANServerFile(filename, frameCache);
        if (selectedNameFilter == filters[24]) result = loadWiresharkFile(filename, frameCache);
        if (selectedNameFilter == filters[25]) result = loadWiresharkSocketCANFile(filename, frameCache);
#ifdef MDF4_SUPPORT
        if (selectedNameFilter == filters[26]) result = loadMDF4File(filename, frameCache);
#endif


        progress.cancel();

        if (result)
        {
            QStringList fileList = filename.split('/');
            fileName = fileList[fileList.length() - 1];
            settings.setValue("FileIO/LoadSaveDirectory", dialog.directory().path());
            return true;
        }
        else
        {
            if (dialog.selectedNameFilter() != filters[0])
            {
                QMessageBox msgBox;
                msgBox.setText("File load completed with errors.\r\nPerhaps you selected the wrong file type?");
                msgBox.exec();
            }
            return false;
        }
    }
    return false;
}


namespace {

/* The loaders autoDetectLoadFile can try. Going through an id rather than calling the loaders
 * directly lets the extension driven fast path and the exhaustive fallback share one list and
 * makes sure no probe is run twice on the same file. */
enum FileProbe
{
    ProbeCanalyzerBLF,
    ProbeNativeCSV,
    ProbeWiresharkSocketCAN,
    ProbeWireshark,
    ProbeTeslaAP,
    ProbeCANServer,
    ProbeCanalyzerASC,
    ProbeCRTD,
    ProbeTrace,
    ProbeVehicleSpy,
    ProbeCanDump,
    ProbeCARBUSAnalyzer,
    ProbeCANHacker,
    ProbeCabana,
    ProbeCANOpen,
    ProbeBusMasterLog,
    ProbePCAN,
    ProbeIXXAT,
    ProbeMicrochip,
    ProbeCANDO,
    ProbeKvaser,
    ProbeCLX000,
    ProbeLawicel,
    ProbeGenericCSV,
    ProbeMDF4
};

//Runs one probe unless it has already been tried for this file. Returns true only if the file was loaded.
bool tryProbe(FileProbe probe, const QString &filename, QVector<CANFrame>* frames, QSet<int> &tried)
{
    if (tried.contains(static_cast<int>(probe))) return false;
    tried.insert(static_cast<int>(probe));

    switch (probe)
    {
    case ProbeCanalyzerBLF:
        qDebug() << "Attempting Canalyzer BLF";
        if (FrameFileIO::isCanalyzerBLF(filename) && FrameFileIO::loadCanalyzerBLF(filename, frames)) {
            qDebug() << "Loaded as Canalyzer BLF successfully!"; return true;
        }
        break;
    case ProbeNativeCSV:
        qDebug() << "Attempting native GVRET CSV";
        if (FrameFileIO::isNativeCSVFile(filename) && FrameFileIO::loadNativeCSVFile(filename, frames)) {
            qDebug() << "Loaded as native GVRET CSV successfully!"; return true;
        }
        break;
    case ProbeWiresharkSocketCAN:
        qDebug() << "Attempting Wireshark SocketCAN";
        if (FrameFileIO::isWiresharkSocketCANFile(filename) && FrameFileIO::loadWiresharkSocketCANFile(filename, frames)) {
            qDebug() << "Loaded as Wireshark SocketCAN successfully!"; return true;
        }
        break;
    case ProbeWireshark:
        qDebug() << "Attempting Wireshark generic";
        if (FrameFileIO::isWiresharkFile(filename) && FrameFileIO::loadWiresharkFile(filename, frames)) {
            qDebug() << "Loaded as Wireshark Log successfully!"; return true;
        }
        break;
    case ProbeTeslaAP:
        qDebug() << "Attempting Tesla AP Snapshot";
        if (FrameFileIO::isTeslaAPFile(filename) && FrameFileIO::loadTeslaAPFile(filename, frames)) {
            qDebug() << "Loaded as Tesla AP Snapshot successfully!"; return true;
        }
        break;
    case ProbeCANServer:
        qDebug() << "Attempting CANServer Binary Log";
        if (FrameFileIO::isCANServerFile(filename) && FrameFileIO::loadCANServerFile(filename, frames)) {
            qDebug() << "Loaded as CANServer Binary Log successfully!"; return true;
        }
        break;
    case ProbeCanalyzerASC:
        qDebug() << "Attempting CANalyzer ASC";
        if (FrameFileIO::isCanalyzerASC(filename) && FrameFileIO::loadCanalyzerASC(filename, frames)) {
            qDebug() << "Loaded as CANalyzer ASC successfully!"; return true;
        }
        break;
    case ProbeCRTD:
        qDebug() << "Attempting CRTD";
        if (FrameFileIO::isCRTDFile(filename) && FrameFileIO::loadCRTDFile(filename, frames)) {
            qDebug() << "Loaded as CRTD successfully!"; return true;
        }
        break;
    case ProbeTrace:
        qDebug() << "Attempting Vector Trace file";
        if (FrameFileIO::isTraceFile(filename) && FrameFileIO::loadTraceFile(filename, frames)) {
            qDebug() << "Loaded as Trace successfully!"; return true;
        }
        break;
    case ProbeVehicleSpy:
        qDebug() << "Attempting Vehicle Spy CSV";
        if (FrameFileIO::isVehicleSpyFile(filename) && FrameFileIO::loadVehicleSpyFile(filename, frames)) {
            qDebug() << "Loaded as Vehicle Spy successfully!"; return true;
        }
        break;
    case ProbeCanDump:
        qDebug() << "Attempting Candump/Kayak";
        if (FrameFileIO::isCanDumpFile(filename) && FrameFileIO::loadCanDumpFile(filename, frames)) {
            qDebug() << "Loaded as Candump/Kayak successfully!"; return true;
        }
        break;
    case ProbeCARBUSAnalyzer:
        qDebug() << "Attempting CARBUS Analyzer";
        if (FrameFileIO::isCARBUSAnalyzerFile(filename) && FrameFileIO::loadCARBUSAnalyzerFile(filename, frames)) {
            qDebug() << "Loaded as CARBUS Analyzer successfully!"; return true;
        }
        break;
    case ProbeCANHacker:
        qDebug() << "Attempting CANHacker";
        if (FrameFileIO::isCANHackerFile(filename) && FrameFileIO::loadCANHackerFile(filename, frames)) {
            qDebug() << "Loaded as CANHacker successfully!"; return true;
        }
        break;
    case ProbeCabana:
        qDebug() << "Attempting Cabana CSV";
        if (FrameFileIO::isCabanaFile(filename) && FrameFileIO::loadCabanaFile(filename, frames)) {
            qDebug() << "Loaded as Cabana successfully!"; return true;
        }
        break;
    case ProbeCANOpen:
        qDebug() << "Attempting CANOpen Magic CSV";
        if (FrameFileIO::isCANOpenFile(filename) && FrameFileIO::loadCANOpenFile(filename, frames)) {
            qDebug() << "Loaded as CANOpen Magic successfully!"; return true;
        }
        break;
    case ProbeBusMasterLog:
        qDebug() << "Attempting BusMaster Log";
        if (FrameFileIO::isLogFile(filename) && FrameFileIO::loadLogFile(filename, frames)) {
            qDebug() << "Loaded as BusMaster Log successfully!"; return true;
        }
        break;
    case ProbePCAN:
        qDebug() << "Attempting PCAN Viewer";
        if (FrameFileIO::isPCANFile(filename) && FrameFileIO::loadPCANFile(filename, frames)) {
            qDebug() << "Loaded as PCAN successfully!"; return true;
        }
        break;
    case ProbeIXXAT:
        qDebug() << "Attempting IXXAT MiniLog CSV";
        if (FrameFileIO::isIXXATFile(filename) && FrameFileIO::loadIXXATFile(filename, frames)) {
            qDebug() << "Loaded as IXXAT successfully!"; return true;
        }
        break;
    case ProbeMicrochip:
        qDebug() << "Attempting Microchip Log";
        if (FrameFileIO::isMicrochipFile(filename) && FrameFileIO::loadMicrochipFile(filename, frames)) {
            qDebug() << "Loaded as Microchip successfully!"; return true;
        }
        break;
    case ProbeCANDO:
        qDebug() << "Attempting CAN-DO Log";
        if (FrameFileIO::isCANDOFile(filename) && FrameFileIO::loadCANDOFile(filename, frames)) {
            qDebug() << "Loaded as CAN-DO successfully!"; return true;
        }
        break;
    case ProbeKvaser:
        qDebug() << "Attempting Kvaser Log";
        if (FrameFileIO::isKvaserFile(filename))
        {
            if (FrameFileIO::loadKvaserFile(filename, frames, true))  { qDebug() << "Loaded as Kvaser HEX!"; return true; }
            if (FrameFileIO::loadKvaserFile(filename, frames, false)) { qDebug() << "Loaded as Kvaser Decimal!"; return true; }
        }
        break;
    case ProbeCLX000:
        qDebug() << "Attempting CLX000";
        if (FrameFileIO::isCLX000File(filename) && FrameFileIO::loadCLX000File(filename, frames)) {
            qDebug() << "Loaded as CLX000 successfully!"; return true;
        }
        break;
    case ProbeLawicel:
        qDebug() << "Attempting CANDump Lawicel";
        if (FrameFileIO::isLawicelFile(filename) && FrameFileIO::loadLawicelFile(filename, frames)) {
            qDebug() << "Loaded as Lawicel successfully!"; return true;
        }
        break;
    case ProbeGenericCSV:
        qDebug() << "Attempting generic ID/Data CSV";
        if (FrameFileIO::isGenericCSVFile(filename) && FrameFileIO::loadGenericCSVFile(filename, frames)) {
            qDebug() << "Loaded as generic CSV successfully!"; return true;
        }
        break;
    case ProbeMDF4:
#ifdef MDF4_SUPPORT
        qDebug() << "Attempting ASAM MDF4";
        if (FrameFileIO::isMDF4File(filename) && FrameFileIO::loadMDF4File(filename, frames)) {
            qDebug() << "Loaded as ASAM MDF4 successfully!"; return true;
        }
#endif
        break;
    }

    return false;
}

} //anonymous namespace

//Try every format by first using the "is" functions which try to detect whether a given file is a good match to that
//file format or not. Those functions are much less tolerant than the load functions and so should help to discriminate
//whether a file could be loaded or not by a given loader. The loader return is still used in case the guess was wrong.
//The extension only decides which probes get first crack at the file - a file is never rejected for its suffix. If the
//likely candidates all say no, or the extension means nothing to us, every remaining probe is tried before giving up.
bool FrameFileIO::autoDetectLoadFile(QString filename, QVector<CANFrame>* frames)
{
    QFileInfo fi(filename);
    QString ext = fi.suffix().toLower();
    QSet<int> tried;

    // Step 1: Extension based fast path - try the parsers that claim this extension, most likely first.

#ifdef MDF4_SUPPORT
    if (ext == QLatin1String("mf4"))
    {
        if (tryProbe(ProbeMDF4, filename, frames, tried)) return true;
    }
#endif

    if (ext == QLatin1String("blf"))
    {
        if (tryProbe(ProbeCanalyzerBLF, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("pcap") || ext == QLatin1String("pcapng"))
    {
        if (tryProbe(ProbeWiresharkSocketCAN, filename, frames, tried)) return true;
        if (tryProbe(ProbeWireshark, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("can"))
    {
        if (tryProbe(ProbeTeslaAP, filename, frames, tried)) return true;
        if (tryProbe(ProbeCANServer, filename, frames, tried)) return true;
        if (tryProbe(ProbeMicrochip, filename, frames, tried)) return true;
        if (tryProbe(ProbeCANDO, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("asc"))
    {
        if (tryProbe(ProbeCanalyzerASC, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("crt") || ext == QLatin1String("crtd"))
    {
        if (tryProbe(ProbeCRTD, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("trace"))
    {
        if (tryProbe(ProbeTrace, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("trc"))
    {
        if (tryProbe(ProbePCAN, filename, frames, tried)) return true;
        if (tryProbe(ProbeCARBUSAnalyzer, filename, frames, tried)) return true;
        if (tryProbe(ProbeCANHacker, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("log"))
    {
        if (tryProbe(ProbeBusMasterLog, filename, frames, tried)) return true;
        if (tryProbe(ProbeCanDump, filename, frames, tried)) return true;
        if (tryProbe(ProbeMicrochip, filename, frames, tried)) return true;
        if (tryProbe(ProbeCANServer, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("txt"))
    {
        if (tryProbe(ProbeKvaser, filename, frames, tried)) return true;
        if (tryProbe(ProbeCLX000, filename, frames, tried)) return true;
        if (tryProbe(ProbeLawicel, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("avc") || ext == QLatin1String("evc") || ext == QLatin1String("qcc"))
    {
        if (tryProbe(ProbeCANDO, filename, frames, tried)) return true;
    }

    if (ext == QLatin1String("csv"))
    {
        if (tryProbe(ProbeNativeCSV, filename, frames, tried)) return true;
        if (tryProbe(ProbeVehicleSpy, filename, frames, tried)) return true;
        if (tryProbe(ProbeIXXAT, filename, frames, tried)) return true;
        if (tryProbe(ProbeCabana, filename, frames, tried)) return true;
        if (tryProbe(ProbeCANOpen, filename, frames, tried)) return true;
        if (tryProbe(ProbeGenericCSV, filename, frames, tried)) return true;
    }

    // Step 2: The extension was a dead end, so sweep everything that has not run yet. Formats that
    // match on magic numbers go first so they can claim a file before a looser text parser does.

    static const FileProbe remainingProbes[] = {
        ProbeCanalyzerBLF,
#ifdef MDF4_SUPPORT
        ProbeMDF4,
#endif
        ProbeNativeCSV, ProbeWiresharkSocketCAN, ProbeWireshark,
        ProbeTeslaAP, ProbeCANServer, ProbeCanalyzerASC, ProbeCRTD, ProbeTrace,
        ProbeVehicleSpy, ProbeCanDump, ProbeCARBUSAnalyzer, ProbeCANHacker,
        ProbeCabana, ProbeCANOpen, ProbeBusMasterLog, ProbePCAN, ProbeIXXAT,
        ProbeMicrochip, ProbeCANDO, ProbeKvaser, ProbeCLX000, ProbeLawicel,
        ProbeGenericCSV,
    };

    for (FileProbe probe : remainingProbes)
    {
        if (tryProbe(probe, filename, frames, tried)) return true;
    }

    // Step 3: Nothing matched
    QMessageBox msgBox;
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.setWindowTitle("Format Not Recognised");
    msgBox.setText(QString("Could not identify the log format for file:\n%1\n\n"
                           "No parser accepted this file.\n"
                           "Please try selecting the format manually from the file type list.")
                   .arg(fi.fileName()));
    msgBox.exec();
    qDebug() << "autoDetect: no parser matched for" << filename;
    return false;
}

bool FrameFileIO::isVehicleSpyFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;
    bool foundProbableHeader = false;
    bool isMatch = false;
    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try {
        for (int i = 0; i < 10; i++)
        {
            if (!inFile->atEnd())
            {
                line = inFile->readLine().simplified().toUpper();
                if (line.startsWith("LINE") && line.contains("TIME") && line.contains("B1"))
                {
                    foundProbableHeader = true;
                }
            }
        }
        if (foundProbableHeader)
        {
            if (!inFile->atEnd())
            {
                line = inFile->readLine().simplified().toUpper();
                inFile->close();
                QList<QByteArray> tokens = line.split(',');
                if (tokens.length() > 20)
                {
                    if (tok(tokens, 9).toInt(nullptr, 16) > 0) isMatch = true;
                }
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch;
}


//2,2550.368293675,0.003818174999651092,67371008,F,F,HS CAN $119,HS CAN,,119,F,F,00,00,00,00,00,00,0D,8B,,,
//Line,Abs Time(Sec),Rel Time (Sec),Status,Er,Tx,Description,Network,Node,Arb ID,Remote,Xtd,B1,B2,B3,B4,B5,B6,B7,B8,Value,Trigger,Signals
// 0       1             2             3   4  5   6             7     8     9     10     11 12 13 14 15 16 17 18 19  20     21      22
bool FrameFileIO::loadVehicleSpyFile(QString filename, QVector<CANFrame> *frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool pastHeader = false;
    bool foundErrors = false;

    QDateTime now = QDateTime::currentDateTime();
    QDateTime tempTime;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd() && !pastHeader)
    {
        line = inFile->readLine().simplified().toUpper();
        if (line.startsWith("LINE")) lineCounter++;
        if (lineCounter == 2) pastHeader = true;
    }

    if (inFile->atEnd()) foundErrors = true;

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine().simplified().toUpper();

        QList<QByteArray> tokens = line.split(',');
        if (tokens.length() > 20)
        {
            thisFrame.bus = 0;
            thisFrame.setFrameType(QCanBusFrame::DataFrame);
            tempTime = now;
            tempTime = tempTime.addMSecs(static_cast<int64_t>(tok(tokens, 1).toDouble() * 1000.0));
            thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tempTime.toMSecsSinceEpoch() * 1000)));
            if (tok(tokens, 5).startsWith("T")) thisFrame.isReceived = false;
                else thisFrame.isReceived = true;
            thisFrame.setFrameId(static_cast<uint32_t>(tok(tokens, 9).toInt(nullptr, 16)));
            if (tok(tokens, 11).startsWith("T")) thisFrame.setExtendedFrameFormat(true);
                else thisFrame.setExtendedFrameFormat(false);
            QByteArray bytes;
            for (int i = 0; i < 8; i++)
            {
                if (tok(tokens, 12 + i).length() > 0)
                {
                    bytes.append(static_cast<char>(tok(tokens, 12 + i).toInt(nullptr, 16)));
                }
                else break;
            }
            thisFrame.setPayload(bytes);
            frames->append(thisFrame);
        }
        else foundErrors = true;
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveVehicleSpyFile(QString filename, const QVector<CANFrame> *frames)
{
    Q_UNUSED(filename);
    Q_UNUSED(frames);
    return true;
}

bool FrameFileIO::isCRTDFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        line = inFile->readLine().toUpper(); //read out the header first and discard it.

        while (!inFile->atEnd() && lineCounter < 100) {
            lineCounter++;
            line = inFile->readLine().simplified();
            if (line.length() > 2)
            {
                QList<QByteArray> tokens = line.split(' ');
                if (tokens.length() > 2)
                {
                    QByteArray t1 = tok(tokens, 1);
                    char firstChar = t1.isEmpty() ? '\0' : t1[0];
                    if (firstChar >= '1' && firstChar <= '9')
                    {
                        t1.remove(0,1); // Remove leading digit (bus number)
                        firstChar = t1.isEmpty() ? '\0' : t1[0];
                    }
                    if (firstChar == 'R' || firstChar == 'T')
                    {
                        if (t1 == "R29" || t1 == "T29") isMatch = true;
                        if (t1 == "R11" || t1 == "T11") isMatch = true;
                    }
                }
                else isMatch = false;
            }
            if (lineCounter > 10) break;
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch;
}

//CRTD format from Mark Webb-Johnson / OVMS project
// Specification at: https://docs.openvehicles.com/en/latest/crtd/
/*
Sample data in CRTD format
Timestamp appears to be seconds since the epoch
1320745424.000 CXX OVMS Tesla Roadster cando2crtd converted log
1320745424.000 CXX OVMS Tesla roadster log: charge.20111108.csv
1320745424.002 R11 402 FA 01 C3 A0 96 00 07 01
1320745424.015 R11 400 02 9E 01 80 AB 80 55 00
1320745424.066 R11 400 01 01 00 00 00 00 4C 1D
1320745424.105 R11 100 A4 53 46 5A 52 45 38 42
1320745424.106 R11 100 A5 31 35 42 33 30 30 30
1320745424.106 R11 100 A6 35 36 39
1320745424.106 CEV Open charge port door
1320745424.106 R11 100 9B 97 A6 31 03 15 05 06
1320745424.107 R11 100 07 64
123.431 2R11 27E 00 00 00 00 00 00 00 00
123.441 2R11 7C8 00 00 00 00 00 00 00 00
123.451 2R11 402 FD 04 04 0F 10 00 00 07
123.461 2R11 318 92 08 33 0D 07 00 00 00

tokens:
0 = timestamp
1 = line type
2 = ID
3-x = The data bytes
*/
bool FrameFileIO::loadCRTDFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool foundErrors = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    line = inFile->readLine().toUpper(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine().simplified();
        if (line.length() > 2)
        {
            QList<QByteArray> tokens = line.split(' ');
            int multiplier;
            if (tokens.length() > 2)
            {
                int idxOfDecimal = tok(tokens, 0).indexOf('.');
                if (idxOfDecimal > -1) {
                    //int decimalPlaces = tok(tokens, 0).length() - tok(tokens, 0).indexOf('.') - 1;
                    //the result of the above is the # of digits after the decimal.
                    //This program deals in microsecond so turn the value into microseconds
                    multiplier = 1000000; //turn the decimal into full microseconds
                }
                else
                {
                    multiplier = 1; //special case. Assume no decimal means microseconds
                }
                //qDebug() << "decimal places " << decimalPlaces;
                thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<int64_t>((tok(tokens, 0).toDouble() * multiplier))));
                thisFrame.bus = 0;
                char firstChar = tokens[1].isEmpty() ? '\0' : tokens[1][0];
                if (firstChar >= '1' && firstChar <= '9')
                {
                    thisFrame.bus = firstChar - '1';
                    tokens[1].remove(0,1); // Remove leading digit (bus number)
                    firstChar = tokens[1].isEmpty() ? '\0' : tokens[1][0];
                }
                if (firstChar == 'R' || firstChar == 'T')
                {
                    thisFrame.setFrameId(static_cast<uint32_t>(tok(tokens, 2).toInt(nullptr, 16)));
                    if (tok(tokens, 1) == "R29" || tok(tokens, 1) == "T29") thisFrame.setExtendedFrameFormat(true);
                        else thisFrame.setExtendedFrameFormat(false);
                    if (firstChar == 'T') thisFrame.isReceived = false;
                        else thisFrame.isReceived = true;
                    QByteArray bytes(tokens.length() - 3, 0);
                    thisFrame.setFrameType(QCanBusFrame::DataFrame);
                    for (int d = 0; d < bytes.length(); d++)
                    {
                        if (tok(tokens, d + 3) != "")
                        {
                            bytes[d] = static_cast<char>(tok(tokens, d + 3).toInt(nullptr, 16));
                        }
                        else bytes[d] = 0;
                    }
                    thisFrame.setPayload(bytes);
                    frames->append(thisFrame);
                }
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::isCARBUSAnalyzerFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;

    bool isMatch = false;

    // not Text mode because file contains `\r` new lines
    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }
    try
    {
        //read header
        line = inFile->readLine().toUpper();
        if (line.startsWith("@ TEXT @")) return true;
    } catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch;
}

// CARBUS Analayzer trace format https://canhacker.ru/can-trace-format/ :
// header
//@ TEXT @ 2 @ 64 @ 0 @ 591 @ 38782 @ 00:00:38.782 @
//  2 - format version
//14,687	1	0004	4E0	8	24 00 00 00 00 00 00 00	00000000	$
// timestamp: sec,ms - for version 2
//            sec,us - for version 3
bool FrameFileIO::loadCARBUSAnalyzerFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }

    CANFrame thisFrame;
    QString line;
    int lineCounter = 0;
    bool foundErrors = false;

    // readLine() works only with "\n" and "\r\n"
    QString localReadAll = inFile->readAll().replace("\r", "\r\n");

    QTextStream txt(&localReadAll);

    line = txt.readLine().toUpper(); //read out the header

    int version = 3; // current default
    QRegularExpression re("@ TEXT @ (?<version>\\d) @.*");
    QRegularExpressionMatch match = re.match(line);
    if (match.hasMatch()) {
        version = match.captured("version").toInt();
    }

    while (!txt.atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = txt.readLine().simplified();
        if (line.length() > 2)
        {
            QList<QString> tokens = line.split(QRegularExpression("\\s+"));
            if (tokens.length() >= 5)
            {
                QString time = tok(tokens, 0).replace(",", "");
                int64_t timeStamp = time.toInt();
                if (version == 2) {
                    timeStamp *= 1000; // ms -> us
                }

                thisFrame.isReceived = true;
                thisFrame.setFrameType(QCanBusFrame::DataFrame);
                thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<int64_t>(timeStamp)));
                thisFrame.bus = tok(tokens, 1).toInt();
                thisFrame.setFrameId(static_cast<uint32_t>(tok(tokens, 3).toInt(nullptr, 16)));
                thisFrame.setExtendedFrameFormat(thisFrame.frameId() > 0x7FF);
                int numBytes = tok(tokens, 4).toInt(nullptr, 16);
                if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD

                if (tokens.length() >= 5 + numBytes)
                {
                    QByteArray bytes(numBytes, 0);
                    for (int d = 0; d < numBytes; d++)
                    {
                        if (tok(tokens, d + 5) != "")
                        {
                            bytes[d] = static_cast<unsigned char>(tok(tokens, d + 5).toInt(nullptr, 16));
                        }
                        else bytes[d] = 0;
                    }
                    thisFrame.setPayload(bytes);
                    frames->append(thisFrame);
                }
                else
                {
                    foundErrors = true;
                }
            }
            else
            {
                foundErrors = true;
            }
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveCARBUSAnalzyer(QString filename, const QVector<CANFrame>* frames)
{
    if (frames->isEmpty()) return false;

    QFile *outFile = new QFile(filename);
    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }
    QTextStream outTextStream(outFile);

    int lineCounter = 0;

    qint64 minTime = frames->at(0).timeStamp().microSeconds();
    qint64 maxTime = minTime;
    for (int c = 0; c < frames->count(); c++)
    {
        if (frames->at(c).timeStamp().microSeconds() < minTime) minTime = frames->at(c).timeStamp().microSeconds();
        if (frames->at(c).timeStamp().microSeconds() > maxTime) maxTime = frames->at(c).timeStamp().microSeconds();
    }
    qint64 totalTime = maxTime - minTime;
    // looks like a bug in CARBUS format for 3 version. time is in ms, while packets in us.
    totalTime /= 1000;
    QTime someTime(0,0,0);
    someTime = someTime.addMSecs(totalTime);

    // header:
    // @see #loadCARBUSAnalyzer()
    // 14012 = number of packets
    // 15688 = max time - start time  in ms
    //
    // "@ TEXT @ 3 @ 64 @ 0 @ 14012 @ 15688 @ 00:00:15.688 @"
    // saving in version format 3 with microseconds in packets time
    outTextStream << "@ TEXT @ 3 @ 64 @ 0 @ " << frames->count() <<  " @ " << totalTime
                  <<" @ " << someTime.toString("hh:mm:ss.zzz") <<" @\r";

    const unsigned char *data;
    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        auto frame = frames->at(c);

        uint64_t timeStamp = frame.timeStamp().microSeconds();
        QString canId = QString::number(frame.frameId(), 16).toUpper().rightJustified(3, '0').toUtf8();
        QString canDlc = QString::number(frame.payload().length()).toUtf8();

        QString ascii = "";
        QString finalCanData;

        data = reinterpret_cast<const unsigned char *>(frame.payload().constData());
        for (int d = 0; d < frame.payload().length(); d++)
        {
            auto octet = data[d];
            finalCanData.append(QString::number(octet, 16).toUpper().rightJustified(2, '0').toUtf8());
            finalCanData.append(" ");

            QString strCode = QString::number(octet, 16);
            bool conv;
            uint symbolCode = strCode.toInt(&conv, 16);

            if ((symbolCode >= 32 && symbolCode < 126)) {
                QChar localQChar = QChar(symbolCode);
                if (localQChar.toLatin1() != 0) {
                   ascii += QString::fromLocal8Bit(QByteArray::fromHex(strCode.toLatin1()));
              }
            } else {
                ascii += " ";
            }
        }
        finalCanData = finalCanData.trimmed().leftJustified(23, ' ');
        ascii = ascii.leftJustified(8, ' ');
        auto seconds = QString::number(timeStamp / 1000000);
        auto uSeconds = QString::number(timeStamp % 1000000);
        QString localArg = "";
        localArg.append(seconds).append(",").append(uSeconds).append("\t")
                .append(QString::number(frame.bus)).append("\t") // bus channel
                .append("0004").append("\t") // it's CAN frame
                .append(canId).append("\t")
                .append(canDlc).append("\t")
                .append(finalCanData).append("\t")
                .append("00000000").append("\t")
                .append(ascii).append("\t")
                .append("\r");

        qDebug() << localArg;
        outTextStream << localArg;
    }

    outFile->close();
    delete outFile;

    return true;
}

bool FrameFileIO::isCANHackerFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        line = inFile->readLine().toUpper(); //read out the header first and discard it.
        if (line.contains("CANHACKER")) return true;

        while (!inFile->atEnd()) {
            lineCounter++;
            line = inFile->readLine().simplified();
            if (line.length() > 2)
            {
                QList<QByteArray> tokens = line.split(' ');
                if (tokens.length() > 3)
                {
                    if (tok(tokens, 1).toInt(nullptr, 16) > 0)
                    {
                        int len = tok(tokens, 2).toInt();
                        if (len > -1 && len < 9)
                        {
                            isMatch = true;
                        }
                    }
                }
                else isMatch = false;
            }
            if (lineCounter > 10) break;
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch;
}

// CANHacker trace format
// Time   ID     DLC Data                    Comment
// 00[.|,]000 00004000 8 36 47 19 43 01 00 00 80 
bool FrameFileIO::loadCANHackerFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool foundErrors = false;
    int addendumTime = 0;
    double previousTime = 0;


    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    line = inFile->readLine().toUpper(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine().simplified();
        if (line.length() > 2)
        {
            QList<QByteArray> tokens = line.split(' ');
            int multiplier;
            if (tokens.length() > 3)
            {
                int idxOfDecimal = tok(tokens, 0).indexOf('.');
                // If no dot is found, try comma
                if(idxOfDecimal == -1)
                {
                    idxOfDecimal = tok(tokens, 0).indexOf(','); 
                }
                if (idxOfDecimal > -1) {
                    //int decimalPlaces = tok(tokens, 0).length() - tok(tokens, 0).indexOf('.') - 1;
                    //the result of the above is the # of digits after the decimal.
                    //This program deals in microsecond so turn the value into microseconds
                    multiplier = 1000000; //turn the decimal into full microseconds
                }
                else
                {
                    multiplier = 1; //special case. Assume no decimal means microseconds
                }
                //qDebug() << "decimal places " << decimalPlaces;
                if (previousTime > tok(tokens, 0).toDouble()) {
                    addendumTime += 60;
                }
                thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>((tok(tokens, 0).toDouble() + addendumTime) * multiplier)));
                previousTime = tok(tokens, 0).toDouble();
                thisFrame.setFrameId( static_cast<uint32_t>(tok(tokens, 1).toInt(nullptr, 16)) );
                thisFrame.setExtendedFrameFormat((thisFrame.frameId() > 0x7FF));
                thisFrame.isReceived = true;
                thisFrame.setFrameType(QCanBusFrame::DataFrame);
                thisFrame.bus = 0;
                int numBytes = tok(tokens, 2).toInt(nullptr, 16);
                if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                QByteArray bytes( numBytes, 0);
                for (int d = 0; d < numBytes; d++)
                {
                    if (tok(tokens, d + 3) != "")
                    {
                        bytes[d] = static_cast<char>(tok(tokens, d + 3).toInt(nullptr, 16));
                    }
                    else bytes[d] = 0;
                }
                thisFrame.setPayload(bytes);
                frames->append(thisFrame);
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::isCANOpenFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        line = inFile->readLine().toUpper();
        if (!line.contains("CANOPEN MAGIC"))
        {
            inFile->close();
            delete inFile;
            return false;
        }
        line = inFile->readLine();
        line = inFile->readLine();
        line = inFile->readLine();
        line = inFile->readLine();

        while (!inFile->atEnd()) {
            lineCounter++;
            if (lineCounter > 10)
            {
                break;
            }

            line = inFile->readLine().replace('\"', ' ').simplified();
            if (line.length() > 2)
            {
                QList<QByteArray> tokens = line.split(',');
                if (tokens.length() > 11)
                {
                    if (Utility::ParseStringToNum(tok(tokens, 5).simplified()) > 0)
                    {
                        QList<QByteArray> dataTok = tok(tokens, 11).simplified().split(' ');
                        if ( dataTok.length() > -1 && dataTok.length() < 9) isMatch = true;
                    }
                }
                else isMatch = false;
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch;
}

//"Message Number","Time (ms)","Time","Excel Time","Count","ID","Flags","Message Type","Node","Details","Process Data","Data (Hex)","Data (Text)","Data (Decimal)","Length","Raw Message"
//"0","0.000","8:09:42:48.7953090'",43447.7100146116,"","0x2E1","","Default: PDO","","Default: TPDO 2 of Node 0x61 (97)","","10 21 04 00 00 00 00 00 ",". ! . . . . . . ","U:0 S:0","8","10 21 04 00 00 00 00 00"
bool FrameFileIO::loadCANOpenFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool foundErrors = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        qDebug() << "Could not open the file!";
        return false;
    }

    line = inFile->readLine(); //read out the header first and discard it.
    line = inFile->readLine();
    line = inFile->readLine();
    line = inFile->readLine();
    line = inFile->readLine();

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine().replace('\"', ' ').simplified();
        if (line.length() > 2)
        {
            QList<QByteArray> tokens = line.split(',');
            if (tokens.length() > 11)
            {
                thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tok(tokens, 1).simplified().toDouble() * 1000.0)));
                thisFrame.setFrameId(static_cast<uint32_t>(Utility::ParseStringToNum(tok(tokens, 5).simplified())));
                thisFrame.setExtendedFrameFormat( (thisFrame.frameId() > 0x7FF) );
                thisFrame.isReceived = true;
                thisFrame.setFrameType(QCanBusFrame::DataFrame);
                thisFrame.bus = 0;
                QList<QByteArray> dataTok = tok(tokens, 11).simplified().split(' ');
                QByteArray bytes(dataTok.length(), 0);
                for (int d = 0; d < dataTok.length(); d++)
                {
                    if (tok(dataTok, d) != "")
                    {
                        bytes[d] = static_cast<char>(tok(dataTok, d).simplified().toInt(nullptr, 16));
                    }
                    else bytes[d] = 0;
                }
                thisFrame.setPayload(bytes);
                frames->append(thisFrame);
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveCRTDFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    //write in float format with 6 digits after the decimal point
    outFile->write(QString::number(frames->at(0).timeStamp().microSeconds() / 1000000.0, 'f', 6).toUtf8() + tr(" CXX GVRET-PC Reverse Engineering Tool Output V").toUtf8() + QString::number(VERSION).toUtf8());
    outFile->write("\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        outFile->write(QString::number(frame->timeStamp().microSeconds() / 1000000.0, 'f', 6).toUtf8());
        outFile->putChar(' ');

        outFile->write(QString::number(frame->bus + 1).toUtf8());
        if (frame->isReceived) outFile->putChar('R');
        else outFile->putChar('T');

        if (frame->hasExtendedFrameFormat())
        {
            outFile->write("29 ");
        }
        else outFile->write("11 ");
        outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8());
        outFile->putChar(' ');

        for (int temp = 0; temp < dataLen; temp++)
        {
            outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            outFile->putChar(' ');
        }

        outFile->write("\n");
    }
    outFile->close();
    delete outFile;

    return true;
}


bool FrameFileIO::savePCANFile21(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }
    QTextStream out(outFile);

    // Compute OADate (days since 1899-12-30) in local time (OLE Automation Date convention)
    QDateTime oaEpoch(QDate(1899, 12, 30), QTime(0, 0, 0));
    double oaDate = oaEpoch.msecsTo(QDateTime::currentDateTime()) / 86400000.0;

    out << ";$FILEVERSION=2.1\n";
    out << QString(";$STARTTIME=%1\n").arg(oaDate, 0, 'f', 10);
    out << ";$COLUMNS=N,O,T,B,I,d,r,L,D\n";
    out << ";\n";
    out << ";   Message    Time    Type    ID     Rx/Tx\n";
    out << ";   Number     Offset  |  Bus  [hex]  |  Reserved\n";
    out << ";   |          [ms]    |  |    |      |  |  Data Length Code\n";
    out << ";   |          |       |  |    |      |  |  |    Data [hex] ...\n";
    out << ";   |          |       |  |    |      |  |  |    |\n";
    out << ";---+--- ------+------ +- +- --+----- +- +- +--- +- -- -- -- -- -- -- --\n";

    int lineCounter = 0;
    for (int i = 0; i < frames->count(); i++)
    {
        lineCounter++;
        if (lineCounter > 100) { qApp->processEvents(); lineCounter = 0; }

        const CANFrame &frame = frames->at(i);
        double timeMs = frame.timeStamp().microSeconds() / 1000.0;
        int bus = frame.bus + 1;  // PCAN uses 1-based bus numbers

        QString typeStr = (frame.frameType() == QCanBusFrame::RemoteRequestFrame) ? "RR" : "DT";
        QString rxTx   = frame.isReceived ? "Rx" : "Tx";

        QString idStr;
        if (frame.hasExtendedFrameFormat())
            idStr = QString::number(frame.frameId(), 16).toUpper().rightJustified(8, '0');
        else
            idStr = QString::number(frame.frameId(), 16).toUpper().rightJustified(4, '0');

        // Build data bytes string
        QString dataStr;
        const QByteArray payload = frame.payload();
        for (int d = 0; d < payload.length(); d++)
        {
            dataStr += QString::number(static_cast<unsigned char>(payload[d]), 16).toUpper().rightJustified(2, '0');
            if (d < payload.length() - 1) dataStr += " ";
        }

        // Format:  msgnum   time  type  bus   id    rx/tx  -   dlc   data
        out << QString("%1 %2 %3 %4  %5 %6 - %7   %8\n")
                   .arg(i + 1, 7)
                   .arg(timeMs, 10, 'f', 3)
                   .arg(typeStr, -2)
                   .arg(bus)
                   .arg(idStr, -8)
                   .arg(rxTx, -2)
                   .arg(payload.length(), 2)
                   .arg(dataStr);
    }

    out.flush();
    bool ok = (out.status() == QTextStream::Ok);
    outFile->close();
    ok = ok && (outFile->error() == QFileDevice::NoError);
    delete outFile;
    return ok;
}

bool FrameFileIO::savePCANFile30(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }
    QTextStream out(outFile);

    // Compute OADate (days since 1899-12-30) in local time (OLE Automation Date convention)
    QDateTime oaEpoch(QDate(1899, 12, 30), QTime(0, 0, 0));
    double oaDate = oaEpoch.msecsTo(QDateTime::currentDateTime()) / 86400000.0;

    out << ";$FILEVERSION=3.0\n";
    out << QString(";$STARTTIME=%1\n").arg(oaDate, 0, 'f', 10);
    out << ";$COLUMNS=N,O,T,B,I,d,r,L,D\n";
    out << ";\n";
    out << ";   Message    Time    Type       Bus  ID         Rx/Tx\n";
    out << ";   Number     Offset  |          |    [hex]      |  Reserved\n";
    out << ";   |          [ms]    |          |    |          |  |  Data Length Code\n";
    out << ";   |          |       |          |    |          |  |  |    Data [hex] ...\n";
    out << ";   |          |       |          |    |          |  |  |    |\n";
    out << ";---+--- ------+------ +--------- +- --+--------- +- +- +--- +- -- -- -- -- -- -- --\n";

    int lineCounter = 0;
    for (int i = 0; i < frames->count(); i++)
    {
        lineCounter++;
        if (lineCounter > 100) { qApp->processEvents(); lineCounter = 0; }

        const CANFrame &frame = frames->at(i);
        double timeMs = frame.timeStamp().microSeconds() / 1000.0;
        int bus = frame.bus + 1;  // PCAN uses 1-based bus numbers

        // Version 3.0 uses extended type names; DT/RR for standard CAN
        QString typeStr = (frame.frameType() == QCanBusFrame::RemoteRequestFrame) ? "RR" : "DT";
        QString rxTx   = frame.isReceived ? "Rx" : "Tx";

        // Version 3.0 always uses 8 hex digits for extended IDs; standard IDs still 4 digits
        QString idStr;
        if (frame.hasExtendedFrameFormat())
            idStr = QString::number(frame.frameId(), 16).toUpper().rightJustified(8, '0');
        else
            idStr = QString::number(frame.frameId(), 16).toUpper().rightJustified(4, '0');

        // Build data bytes string
        QString dataStr;
        const QByteArray payload = frame.payload();
        for (int d = 0; d < payload.length(); d++)
        {
            dataStr += QString::number(static_cast<unsigned char>(payload[d]), 16).toUpper().rightJustified(2, '0');
            if (d < payload.length() - 1) dataStr += " ";
        }

        // Format:  msgnum   time  type      bus   id          rx/tx  -   dlc   data
        out << QString("%1 %2 %3 %4  %5 %6 - %7   %8\n")
                   .arg(i + 1, 7)
                   .arg(timeMs, 10, 'f', 3)
                   .arg(typeStr, -9)
                   .arg(bus)
                   .arg(idStr, -10)
                   .arg(rxTx, -2)
                   .arg(payload.length(), 2)
                   .arg(dataStr);
    }

    out.flush();
    bool ok = (out.status() == QTextStream::Ok);
    outFile->close();
    ok = ok && (outFile->error() == QFileDevice::NoError);
    delete outFile;
    return ok;
}

bool FrameFileIO::isPCANFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool hasFileVer = false;
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        while (!inFile->atEnd()) {
            lineCounter++;
            if (lineCounter > 25)
            {
                break;
            }
            line = inFile->readLine();
            if (line.startsWith(";$FILEVERSION=")) hasFileVer = true;
            if (line.toUpper().contains("PCAN") && hasFileVer) isMatch = true;
        }
        // Files saved by SavvyCAN carry $FILEVERSION=3.0 but no "PCAN" branding.
        // Accept any file whose header declares a known PCAN/SavvyCAN version number.
        if (hasFileVer && !isMatch) {
            inFile->seek(0);
            while (!inFile->atEnd()) {
                line = inFile->readLine();
                if (line.contains("$FILEVERSION=3.0") ||
                    line.contains("$FILEVERSION=2.1") ||
                    line.contains("$FILEVERSION=2.0") ||
                    line.contains("$FILEVERSION=1.3") ||
                    line.contains("$FILEVERSION=1.1")) {
                    isMatch = true;
                    break;
                }
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch;
}

/*Fixed length lines
    Version 1.1
//;   Message Number
//;   |         Time Offset (ms)
//;   |         |        Type
//;   |         |        |        ID (hex)
//;   |         |        |        |     Data Length Code
//;   |         |        |        |     |   Data Bytes (hex) ...
//;   |         |        |        |     |   |
//;---+--   ----+----  --+--  ----+---  +  -+ -- -- -- -- -- -- --
// 0-6       10-18     21-25   28-35    38  41-? two chars each + space

// Version 1.3
//;   Message   Time    Bus  Type   ID    Reserved
//;   Number    Offset  |    |      [hex] |   Data Length Code
//;   |         [ms]    |    |      |     |   |    Data [hex] ...
//;   |         |       |    |      |     |   |    |
//;---+-- ------+------ +- --+-- ---+---- +- -+-- -+ -- -- -- -- -- -- --
//   0-6       8-20     22 25-26    38  41-? two chars each + space
//     1)      1004.898 1  Tx        079B -  8    02 21 04 00 00 00 00 00

    Version 2.0
;   Message   Time    Type ID     Rx/Tx
;   Number    Offset  |    [hex]  |  Data Length
;   |         [ms]    |    |      |  |  Data [hex] ...
;   |         |       |    |      |  |  |
;---+-- ------+------ +- --+----- +- +- +- +- -- -- -- -- -- -- --
  0-6    8-20     22-23  25-32 34-35 37-38 40-? two chars each + space

    Version 2.1
;   Message    Time    Type    ID     Rx/Tx
;   Number     Offset  |  Bus  [hex]  |  Reserved
;   |          [ms]    |  |    |      |  |  Data Length Code
;   |          |       |  |    |      |  |  |    Data [hex] ...
;   |          |       |  |    |      |  |  |    |
;---+--- ------+------ +- +- --+----- +- +- +--- +- -- -- -- -- -- -- --
  0            1       2  3   4       5  6  7    8 +

  It seems as if Version 2 files might be able to store other protocols like ISO-TP or J1939

*/
bool FrameFileIO::loadPCANFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    int fileVersion = 11;
    bool foundErrors = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine();
        if (line.startsWith(';'))
        {
            if (line.contains("$FILEVERSION=3.0")) fileVersion = 30;
            if (line.contains("$FILEVERSION=2.1")) fileVersion = 21;
            if (line.contains("$FILEVERSION=2.0")) fileVersion = 20;
            if (line.contains("$FILEVERSION=1.3")) fileVersion = 13;
            if (line.contains("$FILEVERSION=1.1")) fileVersion = 11;
            continue;
        }
        if (line.length() > 41)
        {
            line = line.simplified();
            QList<QByteArray> tokens = line.split(' ');
            if (fileVersion == 11)
            {
                if (tokens.length() > 4)
                {
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, (uint64_t)(tok(tokens, 1).toDouble() * 1000.0)));
                    thisFrame.setFrameId(tok(tokens, 3).toUInt(nullptr, 16));
                    if (thisFrame.frameId() < 0x1FFFFFFF)
                    {
                        int numBytes = tok(tokens, 4).toInt();
                        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                        QByteArray bytes(numBytes, 0);
                        thisFrame.isReceived = true;
                        thisFrame.bus = 0;
                        if ((thisFrame.frameId() > 0x10000000) || (tok(tokens, 3).length() >= 8))
                        {
                            thisFrame.setExtendedFrameFormat(true);
                        }
                        else
                        {
                            thisFrame.setExtendedFrameFormat(false);
                        }

                        if (tokens.value(5) == "R") // might be empty!
                        {
                            thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                        }
                        else
                        {
                            thisFrame.setFrameType(QCanBusFrame::DataFrame);
                            for (int d = 0; d < numBytes; d++)
                            {
                                if ((d + 5) < tokens.length() && tok(tokens, d + 5) != "")
                                {
                                    bytes[d] = static_cast<char>(tok(tokens, d + 5).toInt(nullptr, 16));
                                }
                                else bytes[d] = 0;
                            }
                        }
                        thisFrame.setPayload(bytes);
                        frames->append(thisFrame);
                    }
                }
            }
            // Version 1.3
            //;   Message   Time    Bus  Type   ID    Reserved
            //;   Number    Offset  |    |      [hex] |   Data Length Code
            //;   |         [ms]    |    |      |     |   |    Data [hex] ...
            //;   |         |       |    |      |     |   |    |
            //;---+-- ------+------ +- --+-- ---+---- +- -+-- -+ -- -- -- -- -- -- --
            //   0-6       8-20     22 25-26    38  41-? two chars each + space
            //     1)      1004.898 1  Tx    1fff079B -  8    02 21 04 00 00 00 00 00
            //    0          1      2    3       4    5  6    7-?
            else if (fileVersion == 13)
            {
                if (tokens.length() > 6)
                {
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tok(tokens, 1).toDouble() * 1000.0)));
                    thisFrame.setFrameId(tok(tokens, 4).toUInt(nullptr, 16));
                    if (thisFrame.frameId() < 0x1FFFFFFF)
                    {
                        int numBytes = tok(tokens, 6).toInt();
                        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                        QByteArray bytes(numBytes, 0);
                        //qDebug() << thisFrame.payload().length();
                        thisFrame.isReceived = true;
                        thisFrame.bus = tok(tokens, 2).toInt();
                        if ((thisFrame.frameId() > 0x10000000) || (tok(tokens, 4).length() >= 8))
                        {
                            thisFrame.setExtendedFrameFormat(true);
                        }
                        else
                        {
                            thisFrame.setExtendedFrameFormat(false);
                        }
                        if (tokens.value(7) == "R")
                        {
                            thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                        }
                        else
                        {
                            thisFrame.setFrameType(QCanBusFrame::DataFrame);
                            for (int d = 0; d < numBytes; d++)
                            {
                                if ((d + 7) < tokens.length() && tok(tokens, d + 7) != "")
                                {
                                    bytes[d] = static_cast<char>(tok(tokens, d + 7).toInt(nullptr, 16));
                                }
                                else bytes[d] = 0;
                            }
                        }
                        thisFrame.setPayload(bytes);
                        frames->append(thisFrame);
                    }
                }
            }
            else if (fileVersion == 20)
            {
                if (tokens.length() > 5)
                {
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tok(tokens, 1).toDouble() * 1000.0)));
                    thisFrame.setFrameId(tok(tokens, 3).toUInt(nullptr, 16));
                    if (thisFrame.frameId() < 0x1FFFFFFF)
                    {
                        int numBytes = tok(tokens, 5).toInt();
                        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                        QByteArray bytes(numBytes, 0);
                        //qDebug() << thisFrame.payload().length();
                        thisFrame.isReceived = true;
                        thisFrame.bus = 0;
                        if ((thisFrame.frameId() > 0x10000000) || (tok(tokens, 3).length() >= 8))
                        {
                            thisFrame.setExtendedFrameFormat(true);
                        }
                        else
                        {
                            thisFrame.setExtendedFrameFormat(false);
                        }
                        if (tokens.value(6) == "R")
                        {
                            thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                        }
                        else
                        {
                            thisFrame.setFrameType(QCanBusFrame::DataFrame);
                            for (int d = 0; d < numBytes; d++)
                            {
                                if ((d + 6) < tokens.length() && tok(tokens, d + 6) != "")
                                {
                                    bytes[d] = static_cast<char>(tok(tokens, d + 6).toInt(nullptr, 16));
                                }
                                else bytes[d] = 0;
                            }
                        }
                        thisFrame.setPayload(bytes);
                        frames->append(thisFrame);
                    }
                }
            }
            /*
    Version 2.1
;   Message    Time    Type    ID     Rx/Tx
;   Number     Offset  |  Bus  [hex]  |  Reserved
;   |          [ms]    |  |    |      |  |  Data Length Code
;   |          |       |  |    |      |  |  |    Data [hex] ...
;   |          |       |  |    |      |  |  |    |
;---+--- ------+------ +- +- --+----- +- +- +--- +- -- -- -- -- -- -- --
  0            1       2  3   4       5  6  7    8 +
            */
            else if (fileVersion == 30 || fileVersion == 21)
            {
                if (tokens.length() > 7)
                {
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tok(tokens, 1).toDouble() * 1000.0)));
                    thisFrame.setFrameId(tok(tokens, 4).toUInt(nullptr, 16));
                    if (thisFrame.frameId() < 0x1FFFFFFF)
                    {
                        int numBytes = tok(tokens, 7).toInt();
                        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                        QByteArray bytes(numBytes, 0);
                        //qDebug() << thisFrame.payload().length();
                        thisFrame.isReceived = true;
                        thisFrame.bus = tok(tokens, 3).toInt();
                        if ((thisFrame.frameId() > 0x10000000) || (tok(tokens, 4).length() >= 8))
                        {
                            thisFrame.setExtendedFrameFormat(true);
                        }
                        else
                        {
                            thisFrame.setExtendedFrameFormat(false);
                        }
                        if (tok(tokens, 2) == "RR")
                        {
                            thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                        }
                        else
                        {
                            thisFrame.setFrameType(QCanBusFrame::DataFrame);
                            for (int d = 0; d < numBytes; d++)
                            {
                                if ((d + 8) < tokens.length() && tok(tokens, d + 8) != "")
                                {
                                    bytes[d] = static_cast<char>(tok(tokens, d + 8).toInt(nullptr, 16));
                                }
                                else bytes[d] = 0;
                            }
                        }
                        thisFrame.setPayload(bytes);
                        frames->append(thisFrame);
                    }
                }
            }
        }
        //else foundErrors = true;
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

//supporting two styles now and they have very different line layouts. Just checking for the header for now. That should still match only ASC files.
bool FrameFileIO::isCanalyzerASC(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        if (!inFile->atEnd())
        {
            line = inFile->readLine();
            if (!line.startsWith("date")) isMatch = false;
        }
        if (!inFile->atEnd() && isMatch)
        {
            line = inFile->readLine();
            if (!line.startsWith("base")) isMatch = false;
            //this format is identified by its header, so a matching header is the evidence
            else recordsSeen++;
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

//There tends to be four lines of header first. The last of which starts with // so first burn off lines
//until a line starting with // is seen, then the rest are formatted like this:
//Version 8.0:
//47.971842 2 248 Rx d 8 FF FF FF FF FF FF FF FF
//version 8.1
//47244640.194244 CANFD 1 Rx 122 0 0 6 6 00 00 18 12 D2 00 0 0 200000 0 0 0 0 0
//Version 9.0
//0.001371 CANFD 1 Rx 171 A0066_Unknown 0 0 8 8 00 00 07 76 23 00 00 00 230199 119 220000 62e7 46500250 460a0250 20011736 20010205
//Version 16.0.0
//0.008600 1 358 Rx d 8 04 03 50 01 F0 40 54 2C Length = 233910 BitCount = 121 ID = 856
//Version 17.3.0
//0.001684 CANFD 1 Rx 65b 1 0 d 32 f1 01 00 00 50 00 00 00 00 00 00 00 00 00 00 40 00 88 f5 77 17 78 00 00 c0 03 00 00 00 00 00 00 213797 356 303000 11729 46500250 4b140250 20011736 2001040d

//Time bus  id  dir ?  len        databytes                                                                           (Ver 8.0)
//Time bus  id  dir ?  len        databytes (addl info)                                                               (ver 16.0)
//Time type bus dir ID ?          ?         length      length        (bytes) (many values of unknown type)           (ver 8.1)
//Time type bus dir ID SignalName ?         ?           length        length  bytes (then many values of unknown type)(ver 9.0)
//Time Type Bus Dir ID ?          ?         (length)    (Real Length) (bytes) (many values of unknown type)           (Ver 17.3)
//0    1    2   3   4  5          6         7           8             9       10
//This seems like a rather eclectic mix. It's almost arbitrary!
bool FrameFileIO::loadCanalyzerASC(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool foundErrors = false;
    bool inHeader = true;
    int verMajor;
    int verMinor;
    int verRevision;

    thisFrame.setFrameType(QCanBusFrame::DataFrame);
    QList<QByteArray> tokens;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine();
        if (inHeader)
        {
            if (line.startsWith("//"))
            {
                line = line.right(line.length() - 11);
                QList<QByteArray> versionTokens = line.split('.');
                if (versionTokens.length() > 2)
                {
                    verMajor = tok(versionTokens, 0).toInt();
                    verMinor = tok(versionTokens, 1).toInt();
                    verRevision = tok(versionTokens, 2).toInt();
                    qDebug() << "Major: " << verMajor << " Minor:" << verMinor << " Rev:" << verRevision;
                }
            }
            if (line.startsWith("//") ||  lineCounter > 4)
            {
                inHeader = false;
                continue;
            }
        }
        if (inHeader) continue;
        if (line.length() > 2 && !line.startsWith("//"))
        {            
            tokens = line.simplified().split(' ');

            if (tok(tokens, 0).contains("Begin")) continue; //probably begin triggerblock but we're ignoring that.

            //try to do some investigating to see if this line is a CAN frame or not. The file format has many other potential line types it seems...
            if (tokens.length() > 5)
            {
                if (tok(tokens, 3).toUpper().startsWith("RX") || tok(tokens, 3).toUpper().startsWith("TX"))
                {
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tok(tokens, 0).toDouble() * 1000000.0)));
                    if (tok(tokens, 1).contains("CAN")) //the different format I haven't seen a whole lot of, seems to support CANFD in this format
                    {
                        if (tok(tokens, 4).endsWith('x'))
                        {
                            QByteArray copied_id = tok(tokens, 4);
                            copied_id.chop(1);
                            thisFrame.setFrameId(copied_id.toUInt(nullptr, 16));
                            thisFrame.setExtendedFrameFormat(true);
                        }
                        else
                        {
                            thisFrame.setFrameId(tok(tokens, 4).toUInt(nullptr, 16));
                            thisFrame.setExtendedFrameFormat(thisFrame.frameId() > 0x7FF);  //some .asc files have extended IDs without 'x'
                        }

                        int payloadLen = 0;
                        if (tokens.length() > 8) {
                            payloadLen = tok(tokens, 8).toInt();
                        } else {
                            foundErrors = true;
                            continue;
                        }
                        
                        qDebug() << "PayloadLen: " << payloadLen << " Tokens: " << tokens;
                        if (payloadLen > 64)
                        {
                            qDebug() << "Payload length too long. Original line: " << line;
                            foundErrors = true;
                            continue;
                        }
                        if (payloadLen < 0)
                        {
                            qDebug() << "Payload length negative! Original line: " << line;
                            foundErrors = true;
                            continue;
                        }
                        QByteArray bytes(payloadLen, 0);
                        thisFrame.isReceived = tok(tokens, 3).toUpper().contains("RX");
                        thisFrame.bus = tok(tokens, 2).toInt();

                        if (tokAt(tokens, 5, 0) >= '0' && tokAt(tokens, 5, 0) <= '9')
                        {
                            for (int d = 9; d < (9 + payloadLen); d++)
                            {
                                if (tokens.size() > d)
                                {
                                    bytes[d - 9] = static_cast<char>(tok(tokens, d).toInt(nullptr, 16));
                                }
                                else //expected byte wasn't there to read. Set it zero and set error flag
                                {
                                    bytes[d - 9] = 0;
                                    foundErrors = true;
                                    qDebug() << "D:" << d << " Count:" << tokens.size();
                                    qDebug() << "Expected byte missing! Original line: " << line;
                                }
                            }
                            thisFrame.setPayload(bytes);
                        }
                        else
                        {
                            for (int d = 10; d < (10 + payloadLen); d++)
                            {
                                if (tokens.size() > d)
                                {
                                    bytes[d - 10] = static_cast<char>(tok(tokens, d).toInt(nullptr, 16));
                                }
                                else //expected byte wasn't there to read. Set it zero and set error flag
                                {
                                    bytes[d - 10] = 0;
                                    foundErrors = true;
                                    qDebug() << "D:" << d << " Count:" << tokens.size();
                                    qDebug() << "Expected byte missing! Original line: " << line;
                                }
                            }
                            thisFrame.setPayload(bytes);
                        }
                    }
                    else
                    {
                        int payloadLen = tok(tokens, 5).toInt();
                        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint64_t>(tok(tokens, 0).toDouble() * 1000000.0)));
                        if (tok(tokens, 2).endsWith('x'))
                        {
                            QByteArray copied_id = tok(tokens, 2);
                            copied_id.chop(1);
                            thisFrame.setFrameId(copied_id.toUInt(nullptr, 16));
                            thisFrame.setExtendedFrameFormat(true);
                        }
                        else
                        {
                            thisFrame.setFrameId(tok(tokens, 2).toUInt(nullptr, 16));
                            thisFrame.setExtendedFrameFormat(thisFrame.frameId() > 0x7FF);  //some .asc files have extended IDs without 'x'
                        }
                        if (payloadLen > 8)
                        {
                            qDebug() << "Payload length too long. Original line: " << line;
                            foundErrors = true;
                            continue;
                        }
                        if (payloadLen < 0)
                        {
                            qDebug() << "Payload length negative! Original line: " << line;
                            foundErrors = true;
                            continue;
                        }
                        QByteArray bytes(payloadLen, 0);
                        thisFrame.isReceived = tok(tokens, 3).toUpper().contains("RX");
                        thisFrame.bus = tok(tokens, 1).toInt();
                        if (tok(tokens, 4) == "r") thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                        for (int d = 6; d < (6 + payloadLen); d++)
                        {
                            if (tokens.size() > d)
                            {
                                bytes[d - 6] = static_cast<char>(tok(tokens, d).toInt(nullptr, 16));
                            }
                            else //expected byte wasn't there to read. Set it zero and set error flag
                            {
                                bytes[d - 6] = 0;
                                foundErrors = true;
                                qDebug() << "D:" << d << " Count:" << tokens.size();
                                qDebug() << "Expected byte missing! Original line: " << line;
                            }
                        }
                        thisFrame.setPayload(bytes);
                    }
                    frames->append(thisFrame);
                }
            }
        }
        //else foundErrors = true;
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveCanalyzerASC(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    int lineCounter = 0;
    int64_t offsetTime = frames->at(0).timeStamp().microSeconds();

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    for (int c = 0; c < frames->count(); c++)
    {
        if (frames->at(c).timeStamp().microSeconds() < offsetTime) offsetTime = frames->at(c).timeStamp().microSeconds();
    }

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    QDateTime now;
    now = QDateTime::currentDateTime();
    if (offsetTime > 10000000000) //chances are the input file had times as system time so load it
    {
        now.setMSecsSinceEpoch(offsetTime / 1000); //offsetTime was in microseconds
    }
    outFile->write("date " + now.toString("ddd MMM dd h:mm:ss.zzz a yyyy").toUtf8());

    outFile->write("\nbase hex  timestamps absolute\n");
    outFile->write("no internal event logging\n");
    outFile->write("// version 11.0.0\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        uint64_t timeStamp = (frame->timeStamp().microSeconds() - offsetTime) / 1000000ull;
        int tsLen = QString::number(timeStamp).length();
        int precision = 6;
        //vector seems to keep 10 bytes at the start of the line for the timestamp. It should never exceed this
        //and there should never be a precision over 6 digits after the decimal
        if (tsLen > 3) precision = 9 - tsLen;
        outFile->write(QString::number((frame->timeStamp().microSeconds() - offsetTime) / 1000000.0, 'f', precision).rightJustified(10, ' ').toUtf8());
        outFile->putChar(' ');
        outFile->write(QString::number(frame->bus + 1).toUtf8());
        outFile->write("  ");
        if (frames->at(c).hasExtendedFrameFormat())
        {
            outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8());
            outFile->write("x");
        }
        else
        {
            outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(3, '0').toUtf8());
            outFile->write("      ");
        }
        outFile->write("   ");

        if (frames->at(c).isReceived) outFile->write("Rx ");
        else outFile->write("Tx ");

        if (frames->at(c).frameType() == QCanBusFrame::RemoteRequestFrame) outFile->write("r ");
        else outFile->write("d ");

        outFile->write(QString::number(dataLen).toUtf8());
        outFile->write("  ");

        for (int temp = 0; temp < dataLen; temp++)
        {
            outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            outFile->write("  ");
        }

        outFile->write("\n");
    }
    outFile->close();
    delete outFile;

    return true;
}

bool FrameFileIO::isCanalyzerBLF(QString filename)
{
    BLF_FILE_HEADER header;

    QFile *inFile = new QFile(filename);
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }
    inFile->read(reinterpret_cast<char *>(&header), sizeof(header));
    if (qFromLittleEndian(header.sig) == 0x47474F4C)
    {
        qDebug() << "Proper BLF file header token";
        isMatch = true;
    }
    else isMatch = false;

    inFile->close();
    delete inFile;

    return isMatch;
}

//this one is pretty complicated and handled by it's own class
bool FrameFileIO::loadCanalyzerBLF(QString filename, QVector<CANFrame> *frames)
{
    BLFHandler blf;
    return blf.loadBLF(filename, frames);
}

bool FrameFileIO::isNativeCSVFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int fileVersion = 1;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        line = inFile->readLine().toUpper(); //read out the header first and discard it.
        //at(23) needs 24 characters to be there, not 23
        if (line.length() < 24) isMatch = false;
        else if (line.at(23) == 'D') fileVersion = 2; //Dir is found starting at position 23 if this is a V2 file

        if (!line.contains("TIME STAMP")) isMatch = false;
        if (!line.contains("EXTENDED")) isMatch = false;
        if (!line.contains("D1")) isMatch = false;

        if (!inFile->atEnd()) {
            line = inFile->readLine().simplified();
            if (line.length() > 2)
            {
                QList<QByteArray> tokens = line.split(',');
                if (tokens.length() >= 5)
                {
                recordsSeen++; //this line looks like a record of this format
                    if (fileVersion == 1)
                    {
                        if (tok(tokens, 4).toUInt() > 8) isMatch = false;
                    }
                    else if (fileVersion == 2)
                    {
                        if ( tok(tokens, 5).toUInt() > 8) isMatch = false;
                    }
                }
                else isMatch = false;
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;

    return isMatch && (recordsSeen > 0);
}

//The "native" file format for this program
//Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8
//39747828,000005EB,false,Rx,0,8,E8,45,85,4B,4A,28,36,69,
bool FrameFileIO::loadNativeCSVFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int fileVersion = 1;
    uint64_t timeStamp = Utility::GetTimeMS();
    int lineCounter = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    line = inFile->readLine().toUpper(); //read out the header first and discard it.
    /* An empty or stubby file leaves nothing to index into here. QByteArray::at does not bounds
     * check in a release build, so reading position 23 of a shorter line walks off the end. */
    if (line.length() < 24)
    {
        qDebug() << "Native CSV file has no usable header line";
        inFile->close();
        delete inFile;
        return false;
    }
    if (line.at(23) == 'D') fileVersion = 2; //Dir is found starting at position 23 if this is a V2 file

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine().simplified();
        if (line.length() > 2)
        {
            QList<QByteArray> tokens = line.split(',');
            if (tokens.length() >= 5)
            {
                if (tok(tokens, 0).length() > 3)
                {
                    quint64 tstamp = tok(tokens, 0).toULongLong();
                    if (tstamp == 0) tstamp = (quint64)(tok(tokens, 0).toLongLong());
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, tstamp));
                }
                else
                {
                    timeStamp += 5;
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));
                }

                thisFrame.setFrameId(tok(tokens, 1).toUInt(nullptr, 16));
                if (tok(tokens, 2).toUpper().contains("TRUE")) thisFrame.setExtendedFrameFormat(true);
                    else thisFrame.setExtendedFrameFormat(false);

                //fix for faulty files that fail to set the extended flag when they should
                if (thisFrame.frameId() > 0x7FF) thisFrame.setExtendedFrameFormat(true);

                thisFrame.setFrameType(QCanBusFrame::DataFrame);

                if (fileVersion == 1)
                {
                    thisFrame.isReceived = true;
                    thisFrame.bus = tok(tokens, 3).toInt();
                    int lng = tok(tokens, 4).toInt();
                    if (lng > 8) lng = 8;
                    if (lng < 0) lng = 0;
                    if (lng + 5 > tokens.length()) lng = tokens.length() - 5;
                    QByteArray bytes(lng, 0);
                    for (int c = 0; c < lng; c++) bytes[c] = 0;
                    for (int d = 0; d < lng; d++)
                        bytes[d] = static_cast<char>(tok(tokens, 5 + d).toInt(nullptr, 16));
                    thisFrame.setPayload(bytes);
                }
                else if (fileVersion == 2)
                {
                    if (tokAt(tokens, 3, 0) == 'R') thisFrame.isReceived = true;
                    else thisFrame.isReceived = false;
                    thisFrame.bus = tok(tokens, 4).toInt();                    
                    int lng = tok(tokens, 5).toInt();
                    if (lng > 8) lng = 8;
                    if (lng < 0) lng = 0;
                    if (lng + 6 > tokens.length()) lng = tokens.length() - 6;
                    QByteArray bytes(lng, 0);
                    for (int c = 0; c < lng; c++) bytes[c] = 0;
                    for (int d = 0; d < lng; d++)
                        bytes[d] = static_cast<char>(tok(tokens, 6 + d).toInt(nullptr, 16));
                    thisFrame.setPayload(bytes);
                }

                frames->append(thisFrame);
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveNativeCSVFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    outFile->write("Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8");
    outFile->write("\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        outFile->write(QString::number(frame->timeStamp().microSeconds()).toUtf8());
        outFile->putChar(44);

        outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8());
        outFile->putChar(44);

        if (frame->hasExtendedFrameFormat()) outFile->write("true,");
        else outFile->write("false,");

        if (frame->isReceived) outFile->write("Rx,");
        else outFile->write("Tx,");

        outFile->write(QString::number(frame->bus).toUtf8());
        outFile->putChar(44);

        outFile->write(QString::number(dataLen).toUtf8());
        outFile->putChar(44);

        for (int temp = 0; temp < 8; temp++)
        {
            if (temp < dataLen)
                outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            else
                outFile->write("00");
            outFile->putChar(44);
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::openContinuousNative()
{
    QString filename;
    QFileDialog dialog(qApp->activeWindow());
    QSettings settings;

    QStringList filters;
    filters.append(QString(tr("GVRET Logs (*.csv *.CSV)")));

    dialog.setDirectory(settings.value("FileIO/LoadSaveDirectory", dialog.directory().path()).toString());
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilters(filters);
    dialog.setViewMode(QFileDialog::Detail);
    dialog.setAcceptMode(QFileDialog::AcceptSave);

    if (dialog.exec() == QDialog::Accepted)
    {
        filename = dialog.selectedFiles()[0];
        continuousFile.setFileName(filename);

        if (!continuousFile.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            return false;
        }
        continuousFile.write("Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8");
        continuousFile.write("\n");
        settings.setValue("FileIO/LoadSaveDirectory", dialog.directory().path());
        return true;
    }
    return false;
}

bool FrameFileIO::closeContinuousNative()
{
    if (continuousFile.isOpen())
    {
        continuousFile.close();
        return true;
    }
    return false;
}

bool FrameFileIO::writeContinuousNative(const QVector<CANFrame>* frames, int beginningFrame)
{

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    if (!continuousFile.isOpen()) return false;
    qDebug() << "Bgn: " << beginningFrame << "  Count: " << frames->count();
    for (int c = beginningFrame; c < frames->count(); c++)
    {
        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        continuousFile.write(QString::number(frame->timeStamp().microSeconds()).toUtf8());
        continuousFile.putChar(44);

        continuousFile.write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8());
        continuousFile.putChar(44);

        if (frame->hasExtendedFrameFormat()) continuousFile.write("true,");
        else continuousFile.write("false,");

        if (frame->isReceived) continuousFile.write("Rx,");
        else continuousFile.write("Tx,");

        continuousFile.write(QString::number(frame->bus).toUtf8());
        continuousFile.putChar(44);

        continuousFile.write(QString::number(dataLen).toUtf8());
        continuousFile.putChar(44);

        for (int temp = 0; temp < 8; temp++)
        {
            if (temp < dataLen)
                continuousFile.write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            else
                continuousFile.write("00");
            continuousFile.putChar(44);
        }

        continuousFile.write("\n");
    }
    return true;
}

bool FrameFileIO::flushContinuousNative()
{
    if (continuousFile.isOpen())
    {
        return continuousFile.flush();
    }
    return false;
}


bool FrameFileIO::isGenericCSVFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        line = inFile->readLine(); //read out the header first and discard it.

        if (!inFile->atEnd()) {
            line = inFile->readLine();
            if (line.length() > 2)
            {
                recordsSeen++; //this line looks like a record of this format
                QList<QByteArray> tokens = line.split(',');

                int ID = tok(tokens, 0).toInt(nullptr, 16);
                if (ID < 1 || ID > 0x1FFFFFFF) isMatch = false;

                if (tokens.size() < 2)
                {
                    isMatch = false;
                }

                if (isMatch)
                {
                    QList<QByteArray> dataTok = tok(tokens, 1).split(' ');
                    int len = dataTok.length();
                    if (len > 8) isMatch = false;
                    if (len < 2) isMatch = false;
                }
            }
            else isMatch = false;
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

bool FrameFileIO::loadGenericCSVFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    uint64_t timeStamp = Utility::GetTimeMS();
    int lineCounter = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    line = inFile->readLine(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine();
        if (line.length() > 2)
        {
            QList<QByteArray> tokens = line.split(',');

            timeStamp += 5000;
            thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));
            thisFrame.setFrameId(tok(tokens, 0).toUInt(nullptr, 16));
            if (thisFrame.frameId() > 0x7FF) thisFrame.setExtendedFrameFormat(true);
            else thisFrame.setExtendedFrameFormat(false);
            thisFrame.bus = 0;
            thisFrame.setFrameType(QCanBusFrame::DataFrame);
            if (tokens.length() > 1)
            {
                QList<QByteArray> dataTok = tok(tokens, 1).split(' ');
                int dLen = dataTok.length();
                if (dLen > 8) dLen = 8;
                QByteArray bytes(dLen, 0);
                for (int d = 0; d < dLen; d++) bytes[d] = static_cast<char>(tok(dataTok, d).toInt(nullptr, 16));
                thisFrame.setPayload(bytes);
                frames->append(thisFrame);
            }
        }
        else foundErrors = true;
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

//4f5,ff 34 23 45 24 e4
bool FrameFileIO::saveGenericCSVFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    outFile->write("ID,Data Bytes");
    outFile->write("\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8());
        outFile->putChar(44);

        for (int temp = 0; temp < dataLen; temp++)
        {
            outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            outFile->putChar(' ');
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isLogFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        line = inFile->readLine().toUpper();
        if (!line.contains("BUSMASTER")) isMatch = false;

        while (!inFile->atEnd() && line.startsWith("***")) {
            line = inFile->readLine().toUpper();
        }

        if (!inFile->atEnd())
        {
            line = inFile->readLine().toUpper();
            if (line.length() > 1)
            {
                QList<QByteArray> tokens = line.split(' ');
                if (tokens.length() >= 6)
                {
                recordsSeen++; //this line looks like a record of this format
                    QList<QByteArray> timeToks = tok(tokens, 0).split(':');
                    if (timeToks.size() != 4) isMatch = false;

                    int ID = tok(tokens, 3).right(tok(tokens, 3).length() - 2).toInt(nullptr, 16);
                    if (ID < 1 || ID > 0x1FFFFFFF) isMatch = false;
                    if (tok(tokens, 4) != "S" && tok(tokens, 4) != "X" && tok(tokens, 4) != "SR" && tok(tokens, 4) != "XR") isMatch = false;
                    int len = tok(tokens, 5).toInt();
                    if (len > 8) isMatch = false;
                }
                else isMatch = false;
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

//busmaster log file
/*
tokens:
0 = timestamp
1 = Transmission direction
2 = Channel
3 = ID
4 = Type (s = standard, x = extended, sr = standard remote, xr = extended remote)
5 = Data byte length
6-x = The data bytes

Sample chunk of a busmaster log:
***BUSMASTER Ver 2.4.0***
***PROTOCOL CAN***
***NOTE: PLEASE DO NOT EDIT THIS DOCUMENT***
***[START LOGGING SESSION]***
***START DATE AND TIME 8:8:2014 11:49:7:965***
***HEX***
***SYSTEM MODE***
***START CHANNEL BAUD RATE***
***CHANNEL 1 - Kvaser - Kvaser Leaf Light HS #0 (Channel 0), Serial Number- 0, Firmware- 0x00000037 0x00020000 - 500000 bps***
***END CHANNEL BAUD RATE***
***START DATABASE FILES (DBF/DBC)***
***END OF DATABASE FILES (DBF/DBC)***
***<Time><Tx/Rx><Channel><CAN ID><Type><DLC><DataBytes>***
11:49:12:9420 Rx 1 0x023 s 1 40
11:49:12:9440 Rx 1 0x460 s 8 03 E0 00 00 C0 00 00 00
11:49:12:9530 Rx 1 0x023 s 1 40
11:49:12:9680 Rx 1 0x408 s 8 0F 02 00 30 00 00 7F 00
11:49:12:9680 Rx 1 0x40B s 8 00 00 00 00 00 10 60 00
11:49:12:9690 Rx 1 0x045 s 8 40 00 00 00 00 00 00 00
*/
bool FrameFileIO::loadLogFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool foundErrors = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    line = inFile->readLine(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine().toUpper();
        if (line.startsWith("***")) continue;
        if (line.length() > 1)
        {
            QList<QByteArray> tokens = line.split(' ');
            if (tokens.length() >= 6)
            {
                QList<QByteArray> timeToks = tok(tokens, 0).split(':');
                if (timeToks.length() >= 4)
                {
                    uint64_t timeStamp = (tok(timeToks, 0).toUInt() * (1000ul * 1000ul * 60ul * 60ul)) + (tok(timeToks, 1).toUInt() * (1000ul * 1000ul * 60ul))
                          + (tok(timeToks, 2).toUInt() * (1000ul * 1000ul)) + (tok(timeToks, 3).toUInt() * 100ul);
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));
                    if (tokAt(tokens, 1, 0) == 'R') thisFrame.isReceived = true;
                        else thisFrame.isReceived = false;
                    thisFrame.setFrameId(tok(tokens, 3).right(tok(tokens, 3).length() - 2).toUInt(nullptr, 16));
                    if (tok(tokens, 4) == "S") {
                        thisFrame.setExtendedFrameFormat(false);
                        thisFrame.setFrameType(QCanBusFrame::DataFrame);
                    } else if (tok(tokens, 4) == "X") {
                        thisFrame.setExtendedFrameFormat(true);
                        thisFrame.setFrameType(QCanBusFrame::DataFrame);
                    } else if (tok(tokens, 4) == "SR") {
                        thisFrame.setExtendedFrameFormat(false);
                        thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                    } else { // XR
                        thisFrame.setExtendedFrameFormat(true);
                        thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                    }
                    thisFrame.bus = tok(tokens, 2).toInt();

                    int lng = tok(tokens, 5).toInt();
                    if (lng > 8) lng = 8;
                    if (lng < 0) lng = 0;
                    QByteArray bytes(lng, 0);
                    if (thisFrame.frameType() != QCanBusFrame::RemoteRequestFrame) {
                        for (int d = 0; d < lng; d++)
                            bytes[d] = static_cast<char>(tok(tokens, d + 6).toInt(nullptr, 16));
                    }
                    thisFrame.setPayload(bytes);
                    frames->append(thisFrame);
                }
                else foundErrors = true;
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveLogFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    QDateTime timestamp, tempStamp;
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    //timestamp = QDateTime::currentDateTime();

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    outFile->write("***BUSMASTER Ver 3.2.0***\n");
    outFile->write("***PROTOCOL CAN***\n");
    outFile->write("***NOTE: PLEASE DO NOT EDIT THIS DOCUMENT***\n");
    outFile->write("***[START LOGGING SESSION]***\n");
    outFile->write("***START DATE AND TIME ");
    outFile->write(timestamp.toString("d:M:yyyy h:m:s:z").toUtf8());
    outFile->write("***\n");
    outFile->write("***HEX***\n");
    outFile->write("***SYSTEM MODE***\n");
    outFile->write("***START CHANNEL BAUD RATE***\n");
    outFile->write("***CHANNEL 1 - Kvaser - Kvaser Leaf Light HS #0 (Channel 0), Serial Number- 0, Firmware- 0x00000037 0x00020000 - 500000 bps***\n");
    outFile->write("***END CHANNEL BAUD RATE***\n");
    outFile->write("***START DATABASE FILES***\n");
    outFile->write("***END OF DATABASE FILES***\n");
    outFile->write("***<Time><Tx/Rx><Channel><CAN ID><Type><DLC><DataBytes>***\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        tempStamp = QDateTime::fromMSecsSinceEpoch(frame->timeStamp().microSeconds() / 1000);
        outFile->write(tempStamp.toString("hh:mm:ss:zzz").toUtf8());
        if (frame->isReceived) outFile->write(" Rx ");
        else outFile->write(" Tx ");
        // busmaster channel start at 1
        outFile->write(QString::number(frame->bus + 1).toUtf8() + " ");
        outFile->write("0x");
        if (frame->hasExtendedFrameFormat() && frame->frameId() > 0x7FF) {
            outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8());
        } else {
            outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(3, '0').toUtf8());
        }
        if (frame->hasExtendedFrameFormat()) outFile->write(" x");
            else outFile->write(" s");
        if (frame->frameType() == QCanBusFrame::RemoteRequestFrame) outFile->write("r ");
            else outFile->write(" ");
        outFile->write(QString::number(dataLen).toUtf8() + " ");

        if (frame->frameType() != QCanBusFrame::RemoteRequestFrame) {
            for (int temp = 0; temp < dataLen; temp++)
            {
                outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
                outFile->putChar(' ');
            }
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isIXXATFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        line = inFile->readLine().toUpper();
        if (!line.contains("IXXAT")) isMatch = false;

        for (int i = 0; i < 6; i++)
        {
            if (!inFile->atEnd()) line = inFile->readLine().toUpper();
            else isMatch = false;
        }

        if (!line.contains("FORMAT")) isMatch = false;
        //this format is identified by its header block, so matching it is the evidence
        else if (isMatch) recordsSeen++;
    }
    catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

//"00:01:03.03","223","Std","","00 00 00 00 49 00 00 01 "
bool FrameFileIO::loadIXXATFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    uint64_t timeStamp = Utility::GetTimeMS();
    int lineCounter = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    for (int i = 0; i < 7; i++) line = inFile->readLine(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine().toUpper();
        if (line.length() > 1)
        {
            QList<QByteArray> tokens = line.split(',');
            if (line.length() >= 5)
            {
                QString timePortion = Utility::unQuote(tok(tokens, 0));
                QStringList timeToks = timePortion.split(':');
                if (timeToks.length() >= 3)
                {
                    timeStamp = (tok(timeToks, 0).toUInt() * (1000ul * 1000ul * 60ul * 60ul)) + (tok(timeToks, 1).toUInt() * (1000ul * 1000ul * 60ul))
                      + static_cast<uint64_t>(tok(timeToks, 2).toDouble() * (1000.0 * 1000.0));
                }
                else
                {
                    timeStamp = 0;
                    foundErrors = true;
                    continue;
                }
                thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));
                thisFrame.setFrameId(Utility::unQuote(tok(tokens, 1)).toUInt(nullptr, 16));
                QString tempStr = Utility::unQuote(tok(tokens, 2)).toUpper();
                if (tempStr.length() > 0)
                {
                    if (tempStr.at(0) == 'S') thisFrame.setExtendedFrameFormat(false);
                        else thisFrame.setExtendedFrameFormat(true);
                }
                else
                {
                    thisFrame.setExtendedFrameFormat(false);
                    foundErrors = true;
                    continue;
                }

                thisFrame.isReceived = true;
                thisFrame.bus = 0;
                thisFrame.setFrameType(QCanBusFrame::DataFrame);

                QStringList dataToks = Utility::unQuote(tok(tokens, 4)).simplified().split(' ');
                int numBytes = dataToks.length();
                if (numBytes > 8)
                {
                    foundErrors = true;
                    continue;
                }
                QByteArray bytes(numBytes, 0);
                for (int d = 0; d < numBytes; d++) bytes[d] = static_cast<char>(tok(dataToks, d).toInt(nullptr, 16));
                thisFrame.setPayload(bytes);
                frames->append(thisFrame);
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveIXXATFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    QDateTime timestamp, tempStamp;
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    timestamp = QDateTime::currentDateTime();

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    outFile->write("ASCII Trace IXXAT SavvyCAN V" + QString::number(VERSION).toUtf8() + "\n");
    outFile->write("Date: " + timestamp.toString("d:M:yyyy").toUtf8() + "\n");
    outFile->write("Start time: " + timestamp.toString("h:m:s").toUtf8() + "\n");
    timestamp = timestamp.addMSecs((frames->last().timeStamp().microSeconds() - frames->first().timeStamp().microSeconds()) / 1000);
    outFile->write("Stop time: " + timestamp.toString("h:m:s").toUtf8() + "\n");
    outFile->write("Overruns: 0\n");
    outFile->write("Baudrate: 500 kbit/s\n"); //could be a lie... this code has no way to know the baud rate (at the moment)
    outFile->write("\"Time\",\"Identifier (hex)\",\"Format\",\"Flags\",\"Data (hex)\"\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        tempStamp = QDateTime::fromMSecsSinceEpoch(frame->timeStamp().microSeconds() / 1000);
        outFile->write("\"" + tempStamp.toString("h:m:s.").toUtf8() + tempStamp.toString("z").rightJustified(3, '0').toUtf8() + "\"");

        outFile->write(",\"" + QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8() + "\"");
        if (frame->hasExtendedFrameFormat()) outFile->write(",\"Ext\"");
            else outFile->write(",\"Std\"");
        outFile->write(",\"\",\"");

        for (int temp = 0; temp < dataLen; temp++)
        {
            outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            outFile->putChar(' ');
        }

        outFile->write("\"\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isCANDOFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    int lineCounter = 0;
    QByteArray data;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }

    //this file format is in static 12 byte blocks.
    //Bytes 0 - 1 are a time stamp
    //Bytes 2 - 3 are the data length (top 4 bits) then ID (bottom 11 bits)
    //Bytes 4 - 11 are the data bytes (padded with FF for bytes not used)
    try
    {
        while (!inFile->atEnd() && lineCounter < 200)
        {
            lineCounter++;

            data = inFile->read(12);
            /* A record is exactly 12 bytes. A short read at the end of a truncated file used to
             * fall straight through to data[3] and data[4 + len], which reads past the end. */
            if (data.length() < 12)
            {
                isMatch = false;
                break;
            }

            int ID = ((data[3] & 0x0F) * 256 + data[2]);
            int len = data[3] >> 4;

            if (len <= 8 && ID <= 0x7FF)
            {
                if (len < 8)
                {
                    if (data[4 + len] != static_cast<char>(0xFF)) isMatch = false;
                }
                recordsSeen++;
            }
            else isMatch = false;
        }
    }
    catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

bool FrameFileIO::loadCANDOFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    int lineCounter = 0;
    QByteArray data;
    int timeOffset = 0;
    int64_t lastTimeStamp = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }

    //this file format is in static 12 byte blocks.
    //Bytes 0 - 1 are a time stamp
    //Bytes 2 - 3 are the data length (top 4 bits) then ID (bottom 11 bits)
    //Bytes 4 - 11 are the data bytes (padded with FF for bytes not used)

    while (!inFile->atEnd())
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        data = inFile->read(12);
        if (data.length() < 12)
        {
            foundErrors = true;
            break; //truncated trailing record
        }
        const unsigned char *uData = reinterpret_cast<const unsigned char *>(data.constData());

        thisFrame.bus = 0;
        thisFrame.isReceived = true;
        thisFrame.setExtendedFrameFormat(false); //format is incapable of extended frames
        thisFrame.setFrameType(QCanBusFrame::DataFrame);
        qint64 tempStamp;
        tempStamp = 1000000ul * (uData[0] >> 2);
        tempStamp += (((uData[0] & 3) << 8) + uData[1]) * 1000;
        tempStamp += timeOffset;
        if (tempStamp < lastTimeStamp)
        {
            timeOffset += 60000000ul;
        }
        lastTimeStamp = tempStamp;
        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, tempStamp));
        thisFrame.setFrameId(((uData[3] & 0x0F) * 256 + uData[2]) & 0x7FF);
        int numBytes = uData[3] >> 4;
        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
        QByteArray bytes(numBytes, 0);

        if (numBytes <= 8 && thisFrame.frameId() <= 0x7FF)
        {
            for (int d = 0; d < numBytes; d++) bytes[d] = data[4 + d];
            thisFrame.setPayload(bytes);
            frames->append(thisFrame);
        }
        else foundErrors = true;
    }

    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveCANDOFile(QString filename, const QVector<CANFrame>* frames)
{
    if (frames->isEmpty()) return false;

    QFile *outFile = new QFile(filename);
    int lineCounter = 0;
    QByteArray data;
    CANFrame thisFrame;
    int id;
    qint64 ms;

    const unsigned char *inData;
    int inDataLen;
    const CANFrame *frame;

    if (!outFile->open(QIODevice::WriteOnly))
    {
        delete outFile;
        return false;
    }

    data.reserve(13);

    //The initial frame in official files sets the global time but I don't care so it is set all zeros here.
    thisFrame = frames->at(0);
    ms = (thisFrame.timeStamp().microSeconds() / 1000);
    data[0] = (((ms / 1000) % 60) << 2) + ((ms % 1000) >> 8);
    data[1] = (char)(ms & 0xFF);
    data[2] = (char)0xFF;
    data[3] = (char)0xFF;
    for (int l = 0; l < 8; l++) data[4 + l] = 0;
    outFile->write(data);

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        inData = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        inDataLen = frame->payload().size();

        for (int j = 0; j < 8; j++) data[4 + j] = (char)0xFF;

        if (!frame->hasExtendedFrameFormat())
        {
            ms = (frame->timeStamp().microSeconds() / 1000);
            id = frame->frameId() & 0x7FF;
            data[0] = (((ms / 1000) % 60) << 2) + ((ms % 1000) >> 8);
            data[1] = (char)(ms & 0xFF);
            data[2] = (char)(id & 0xFF);
            data[3] = (char)((id >> 8) + (inDataLen << 4));
            for (int d = 0; d < inDataLen; d++) data[4 + d] = (char)inData[d];
            outFile->write(data);
        }
    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isMicrochipFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    bool inComment = false;
    int lineCounter = 0;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        while (!inFile->atEnd() && lineCounter < 100) {
            lineCounter++;

            line = inFile->readLine();
            if (line.length() > 2)
            {
                recordsSeen++; //this line looks like a record of this format
                if (line.startsWith("//"))
                {
                    inComment = !inComment;
                }
                else
                {
                    if (!inComment)
                    {
                        QList<QByteArray> tokens = line.split(';');
                        if (tokens.length() >= 4)
                        {
                            int ID = Utility::ParseStringToNum(tok(tokens, 2));
                            if (ID < 1 || ID > 0x1FFFFFFF) isMatch = false;
                            int len = tok(tokens, 3).toInt();
                            if ( len > 8 || len < 0 ) isMatch = false;
                            if ( (len + 4)  < tokens.length() ) isMatch = false;
                        }
                        else isMatch = false;
                    }
                }
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

//log file from microchip tool
/*
tokens:
0 = timestamp
1 = Transmission direction
2 = ID
3 = Data byte length
4-x = The data bytes
*/
bool FrameFileIO::loadMicrochipFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    bool inComment = false;
    long long timeStamp;
    int lineCounter = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    //line = inFile->readLine(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine();
        if (line.length() > 2)
        {
            if (line.startsWith("//"))
            {
                inComment = !inComment;
            }
            else
            {
                if (!inComment)
                {
                    QList<QByteArray> tokens = line.split(';');
                    if (tokens.length() >= 4)
                    {
                        timeStamp = tok(tokens, 0).toInt() * 1000;
                        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));
                        if (tokAt(tokens, 1, 0) == 'R') thisFrame.isReceived = true;
                            else thisFrame.isReceived = false;
                        thisFrame.setFrameType(QCanBusFrame::DataFrame);
                        thisFrame.setFrameId(static_cast<quint32>( Utility::ParseStringToNum(tok(tokens, 2))) );
                        if (thisFrame.frameId() <= 0x7FF) thisFrame.setExtendedFrameFormat(false);
                            else thisFrame.setExtendedFrameFormat(true);
                        thisFrame.bus = 0;
                        int numBytes = tok(tokens, 3).toInt();
                        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                        QByteArray bytes(numBytes, 0);
                        if (thisFrame.payload().length() > 8) thisFrame.payload().resize(8);
                        if (thisFrame.payload().length() + 4 > tokens.length()) thisFrame.payload().resize( tokens.length() - 4 );
                        for (int d = 0; d < numBytes; d++) bytes[d] = static_cast<char>( Utility::ParseStringToNum(tok(tokens, 4 + d)) );
                        thisFrame.setPayload(bytes);
                        frames->append(thisFrame);
                    }
                    else foundErrors = true;
                }
            }
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

/*
1247;RX;0xC2;8;0x5C;0x87;0x00;0x00;0x01;0x00;0x00;0x1C
1218;RX;0x236;1;0x00;0x00;0x00;0x00;0x00;0x00;0x00;0xF0

tokens:
0 = timestamp in ms
1 = direction (RX, TX)
2 = ID (in hex with 0x prefix)
3 = data length
4-x = data bytes in hex with 0x prefix
*/
bool FrameFileIO::saveMicrochipFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    QDateTime timestamp, tempStamp;
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    timestamp = QDateTime::currentDateTime();

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    outFile->write("//---------------------------------\n");
    outFile->write("Microchip Technology Inc.\n");
    outFile->write("CAN BUS Analyzer\n");
    outFile->write("SavvyCAN Exporter\n");
    outFile->write("Logging Started: ");
    outFile->write(timestamp.toString("d/M/yyyy h:m:s").toUtf8());
    outFile->write("\n");
    outFile->write("//---------------------------------\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        outFile->write(QString::number((frame->timeStamp().microSeconds() / 1000)).toUtf8());
        if (frame->isReceived) outFile->write(";RX;");
        else outFile->write(";TX;");
        outFile->write("0x" + QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8() + ";");
        outFile->write(QString::number(dataLen).toUtf8() + ";");

        for (int temp = 0; temp < dataLen; temp++)
        {
            outFile->write("0x" + QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            outFile->putChar(';');
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isTraceFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        while (!inFile->atEnd() && lineCounter < 100) {
            lineCounter++;

            line = inFile->readLine();
            line = line.trimmed();
            if (line.length() > 2)
            {
                recordsSeen++; //this line looks like a record of this format
                if (line.startsWith(";"))
                {
                    // a comment. Ignore it.
                }
                else
                {
                    QList<QByteArray> tokens = line.split('\t');
                    if (tokens.length() >= 5)
                    {
                        QList<QByteArray> timestampToks = tok(tokens, 1).split(':');
                        if (timestampToks.size() != 4) isMatch = false;

                        long ID = tok(tokens, 2).toLong(nullptr, 16);
                        if (ID < 1 || ID > 0x1FFFFFFF) isMatch = false;
                        int len = tok(tokens, 3).toInt();
                        if (len > 8 || len < 0) isMatch = false;
                        QList<QByteArray> dataToks = tok(tokens, 4).split(' ');
                        if (len > dataToks.length()) isMatch = false;
                    }
                    else isMatch = false;
                }
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

/*
;  CAN Logger trace file
;  Device Serial Number :
;  Start Time : Tue, Nov 17, 2015 :: 11:19:59
;
;  Column description :
;  ~~~~~~~~~~~~~~~~~~~~~
;
;   + Message Number
;   |
;   |     	     + Time Stamp (ms)
;   |     	     |
;   |     	     |      	    + Message ID (hex)
;   |     	     |      	    |
;   |     	     |      	    |   	+ Data Length Code
;   |     	     |      	    |   	|
;   |     	     |      	    |   	|	 + Data Bytes (hex)
;   |     	     |      	    |   	|	 |
;---+-----	-----+------	----+---	+	-+ -- -- -- -- -- -- --
         0	00:00:00:0008	00000268	8	55 00 84 03 A8 0D 38 00
         1	00:00:00:0021	0000000E	8	1F D3 3F FF 08 FF E0 CB

It appears that all lines that start in a semicolon are comments
The rest of the lines need the whitespace stripped from beginning and end
and then it appears to be tab delimited. The first field is a sequence number
and irrelevant. The second field is a funky timestamp, then message id, etc as
shown in the file comments. The bytes seem to be space delimited and in hex
*/

bool FrameFileIO::loadTraceFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    long long timeStamp = 0;
    int lineCounter = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine();
        line = line.trimmed();
        if (line.length() > 2)
        {
            if (line.startsWith(";"))
            {
                // a comment. Ignore it.
            }
            else
            {
                QList<QByteArray> tokens = line.split('\t');
                if (tokens.length() >= 5)
                {
                    QList<QByteArray> timestampToks = tok(tokens, 1).split(':');
                    
                    if (timestampToks.length() >= 4) {
                        timeStamp = tok(timestampToks, 0).toInt() * 1000000l * 60 * 60;
                        timeStamp += tok(timestampToks, 1).toInt() * 1000000l * 60;
                        timeStamp += tok(timestampToks, 2).toInt() * 1000000l;
                        timeStamp += tok(timestampToks, 3).toInt() * 100;
                    } else {
                        timeStamp = 0; // Or whatever fallback
                        foundErrors = true;
                        continue;
                    }

                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, static_cast<uint32_t>(timeStamp)));

                    thisFrame.setFrameId(static_cast<uint32_t>(tok(tokens, 2).toLong(nullptr, 16)));
                    if (thisFrame.frameId() <= 0x7FF) thisFrame.setExtendedFrameFormat(false);
                        else thisFrame.setExtendedFrameFormat(true);
                    thisFrame.bus = 0;
                    thisFrame.setFrameType(QCanBusFrame::DataFrame);
                    int numBytes = tok(tokens, 3).toInt();
                    if (numBytes > 8) numBytes = 8;
                    if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                    if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                    QByteArray bytes(numBytes, 0);
                    QList<QByteArray> dataToks = tok(tokens, 4).split(' ');
                    int limit = qMin(numBytes, (int)dataToks.length());
                    for (int d = 0; d < limit; d++) bytes[d] = static_cast<char>(tok(dataToks, d).toInt(nullptr, 16));
                    thisFrame.setPayload(bytes);
                    frames->append(thisFrame);
                }
                else foundErrors = true;
            }
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveTraceFile(QString filename, const QVector<CANFrame> * frames)
{
    QFile *outFile = new QFile(filename);
    QDateTime timestamp;
    int lineCounter = 0;
    int64_t tempTime;
    int tempTimePiece;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    timestamp = QDateTime::currentDateTime();

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    outFile->write(";  SavvyCAN CAN Logger trace file\n");
    outFile->write(";  Device Serial Number : 0000 \n");
    outFile->write(";  Start Time : ");
    outFile->write(timestamp.toString("ddd, MMM dd, yyyy :: h:m:s\n").toUtf8());
    outFile->write(";\n");
    outFile->write(";  Column description :\n");
    outFile->write(";  ~~~~~~~~~~~~~~~~~~~~~\n");
    outFile->write(";\n");
    outFile->write(";   + Message Number\n");
    outFile->write(";   |\n");
    outFile->write(";   |     	     + Time Stamp (ms)\n");
    outFile->write(";   |     	     |\n");
    outFile->write(";   |     	     |      	    + Message ID (hex)\n");
    outFile->write(";   |     	     |      	    |\n");
    outFile->write(";   |     	     |      	    |   	+ Data Length Code\n");
    outFile->write(";   |     	     |      	    |   	|\n");
    outFile->write(";   |     	     |      	    |   	|	 + Data Bytes (hex)\n");
    outFile->write(";   |     	     |      	    |   	|	 |\n");
    outFile->write(";---+-----	-----+------	----+---	+	-+ -- -- -- -- -- -- --\n");


    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if ((lineCounter % 100) == 0)
        {
            qApp->processEvents();
            //lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

         //1F D3 3F FF 08 FF E0 CB
        outFile->write(QString::number(lineCounter).rightJustified(10, ' ').toUtf8());
        outFile->write("\t");

        tempTime = frame->timeStamp().microSeconds();
        tempTimePiece = static_cast<int>(tempTime / 1000000l / 60 / 60);
        tempTime -= tempTimePiece * 1000000l * 60 * 60;
        outFile->write(QString::number(tempTimePiece).rightJustified(2, '0').toUtf8());
        outFile->write(":");

        tempTimePiece = static_cast<int>(tempTime / 1000000l / 60);
        tempTime -= tempTimePiece * 1000000l * 60;
        outFile->write(QString::number(tempTimePiece).rightJustified(2, '0').toUtf8());
        outFile->write(":");

        tempTimePiece = static_cast<int>(tempTime / 1000000l);
        tempTime -= tempTimePiece * 1000000l;
        outFile->write(QString::number(tempTimePiece).rightJustified(2, '0').toUtf8());
        outFile->write(":");

        tempTimePiece = static_cast<int>(tempTime / 100);
        outFile->write(QString::number(tempTimePiece).rightJustified(4, '0').toUtf8());
        outFile->write("\t");

        outFile->write(QString::number(frame->frameId(), 16).toUpper().rightJustified(8, '0').toUtf8() + "\t");

        outFile->write(QString::number(dataLen).toUtf8() + "\t");

        for (int temp = 0; temp < dataLen; temp++)
        {
            outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            outFile->putChar(' ');
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::saveCanDumpFile(QString filename, const QVector<CANFrame> * frames)
{
    QFile *outFile = new QFile(filename);
    QDateTime timestamp;
    int lineCounter = 0;
    double tempTime;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    timestamp = QDateTime::currentDateTime();

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if ((lineCounter % 100) == 0)
        {
            qApp->processEvents();
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        outFile->write("(");

        tempTime = frame->timeStamp().microSeconds() / 1000000.0;
        outFile->write(QString::number(tempTime,'f', 6).rightJustified(17, '0').toUtf8());
        outFile->write(") vcan0 ");

        if (frame->hasExtendedFrameFormat()) {
            outFile->write(QString::number(frame->frameId(), 16).rightJustified(8,'0').toUpper().toUtf8());
        } else {
            outFile->write(QString::number(frame->frameId(), 16).rightJustified(3,'0').toUpper().toUtf8());
        }

        outFile->write("#");

        if (frame->frameType() == QCanBusFrame::RemoteRequestFrame) {
            outFile->write("R");
            outFile->write(QString::number(dataLen).toUtf8());
        } else {
            for (int temp = 0; temp < dataLen; temp++)
            {
                outFile->write(QString::number(data[temp], 16).rightJustified(2,'0').toUpper().toUtf8());
            }
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isCanDumpFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    QList<QByteArray> tokens;
    QRegularExpression timeExp(QRegularExpression::anchoredPattern("^\\((\\S+)\\)$")); //anchored pattern causes exact match
    QRegularExpression IdValExp(QRegularExpression::anchoredPattern("^(\\S+)#(\\S+)$"));
    QRegularExpression valExp("(\\S{2})");
    int lineCounter = 0;
    bool isMatch = true;
    bool ret;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        while (!inFile->atEnd() && lineCounter < 100) {
            lineCounter++;

            line = inFile->readLine().toUpper();
            if (line.length() > 1)
            {
                recordsSeen++; //this line looks like a record of this format
                /* tokenize */
                tokens.clear();
                tokens = line.simplified().split(' ');
                if(tokens.size() < 3) isMatch = false;

                /* timestamp */                
                QRegularExpressionMatch timeExpMatched = timeExp.match(tok(tokens, 0));
                if(!timeExpMatched.hasMatch()) {
                    isMatch = false;
                }

                /*uint64_t timestamp = (uint64_t)*/(timeExpMatched.captured(1).toDouble(&ret) /** (double)1000000.0*/);
                if(!ret) isMatch = false;

                if (line.contains('[')) //the expanded format
                {
                    //(1551774790.942758) can1 7A8 [8] F4 DC D1 83 0E 02 00 00
                    //     0               1     2   3  4 5  6  7  8  9  10 11
                    if (tokens.size() < 4)
                    {
                        isMatch = false;
                        continue;
                    }
                    int ID = tok(tokens, 2).toULong(nullptr, 16);
                    if (ID > 0x1FFFFFFF || ID == 0) isMatch = false;
                    if (tok(tokens, 3).size() < 2) {
                        isMatch = false;
                        continue;
                    }
                    int len = tokAt(tokens, 3, 1) - '0';
                    if (len < 0 || len > 8) isMatch = false;
                }
                else  //the more concise format
                {
                    /* ID & value */
                    //qDebug() << tok(tokens, 2);
                    if (tokens.size() < 3)
                    {
                        isMatch = false;
                        continue;
                    }


                    QRegularExpressionMatch IdValExpMatched = IdValExp.match(tok(tokens, 2));
                    if(!IdValExpMatched.hasMatch())
                    {
                        isMatch = false;
                        continue;
                    }

                    /* ID */
                    /*int ID = */IdValExpMatched.captured(1).toInt(&ret, 16);

                    QString val= IdValExpMatched.captured(2);

                    int len = 0;
                    if (val.startsWith("R") && val.at(1).isDigit()) {
                        len = val.at(1).toLatin1() - '0';
                        if (len < 0 || len > 8)
                        {
                            isMatch = false;
                            continue;
                        }
                    } else {
                        /* val byte per byte */
                        int lng = 0;
                        QRegularExpressionMatch valExpMatch;
                        QRegularExpressionMatchIterator i = valExp.globalMatch(val);
                        while (i.hasNext()) {
                            valExpMatch = i.next();
                            lng++;
                            if (lng > 8)
                            {
                                isMatch = false;
                                break;
                            }
                            /*int data = */valExpMatch.captured(1).toInt(&ret, 16);
                            if(!ret)
                            {
                                isMatch = false;
                                break;
                            }

                        }
                    }
                }
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

/*
   (0.003800) vcan0 164#0000c01aa8000013
                       or
   (1551774790.942758) can1 7A8 [8] F4 DC D1 83 0E 02 00 00
*/
bool FrameFileIO::loadCanDumpFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    QList<QByteArray> tokens;
    QRegularExpression timeExp(QRegularExpression::anchoredPattern("^\\((\\S+)\\)$")); //anchored pattern causes exact match
    QRegularExpression IdValExp(QRegularExpression::anchoredPattern("^(\\S+)#(\\S+)$"));
    QRegularExpression valExp("(\\S{2})");
    int lineCounter = 0;
    bool ret;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine().toUpper();
        if (line.length() > 1)
        {
            /* tokenize */
            tokens.clear();
            tokens = line.simplified().split(' ');
            if(tokens.size()<3) continue;

            /* timestamp */
            QRegularExpressionMatch timeExpMatched = timeExp.match(tok(tokens, 0));
            if(!timeExpMatched.hasMatch()) continue;
            
            //Sort out the bus
            std::string busString = tok(tokens, 1).toStdString();
            const char* busStringPtr = busString.c_str();
            
            int busNum = 0;
            
            //Search for where we have a bus number (skipping the can or vcan text)
            for (unsigned int i = 0; i < busString.length(); i++)
            {
                if (busStringPtr[i] >= '0' && busStringPtr[i] <= '9')
                {
                    //Found where the number starts
                    busNum = atoi(busStringPtr + i);
                    break;
                }
            }
            
            thisFrame.bus = busNum;
            
            thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, (uint64_t)(timeExpMatched.captured(1).toDouble(&ret) * (double)1000000.0)));
            if(!ret) continue;

            if (line.contains('[')) //the expanded format (second one from the above list)
            {
                //(1551774790.942758) can1 7A8 [8] F4 DC D1 83 0E 02 00 00
                //(1551774790.942758) can1 7A8 [08] F4 DC D1 83 0E 02 00 00
                //     0               1     2   3  4 5  6  7  8  9  10 11
                thisFrame.setFrameId(tok(tokens, 2).toLong(nullptr, 16));
                if (thisFrame.frameId() > 0x7FF) thisFrame.setExtendedFrameFormat(true);
                else thisFrame.setExtendedFrameFormat(false);
                thisFrame.setFrameType(QCanBusFrame::DataFrame);
                int numBytes;
		if (tokAt(tokens, 3, 2) == ']')
		    numBytes = tokAt(tokens, 3, 1) - '0';
		else
		    numBytes = (tokAt(tokens, 3, 1) - '0')*10 + (tokAt(tokens, 3, 2) - '0');
                if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
                if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
                QByteArray bytes(numBytes, 0);
                for (int c = 0; c < numBytes; c++)
                {
                    if ((4 + c) < tokens.size()) bytes[c] = static_cast<char>(tok(tokens, 4 + c).toInt(nullptr, 16));
                }
                thisFrame.setPayload(bytes);
            }
            else  //the more concise format (first one from list above)
            {
                /* ID & value */
                //qDebug() << tok(tokens, 2);
                QRegularExpressionMatch IdValExpMatched = IdValExp.match(tok(tokens, 2));
                if(!IdValExpMatched.hasMatch())
                {
                    qDebug() << "ID regex didn't match!";
                    continue;
                }

                /* ID */
                thisFrame.setFrameId(static_cast<uint32_t>(IdValExpMatched.captured(1).toInt(&ret, 16)));
                if (IdValExpMatched.captured(1).length() > 3)
                {
                    thisFrame.setExtendedFrameFormat(true);
                }
                else
                {
                    thisFrame.setExtendedFrameFormat(false);
                }

                QString val = IdValExpMatched.captured(2);

                QByteArray bytes;
                if (val.startsWith("R") && val.at(1).isDigit()) {
                    thisFrame.payload().resize( val.at(1).toLatin1() - '0' );
                    thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                } else {
                    thisFrame.setFrameType(QCanBusFrame::DataFrame);
                    /* val byte per byte */
                    QRegularExpressionMatch valExpMatch;
                    QRegularExpressionMatchIterator i = valExp.globalMatch(val);
                    while (i.hasNext())
                    {
                        valExpMatch = i.next();
                        bytes.append((char)valExpMatch.captured(1).toInt(&ret, 16));
                        if(!ret) continue;
                    }
                }
                thisFrame.setPayload(bytes);
            }

            /*NB: should we make sure len <= 8? */
            thisFrame.isReceived = true;
       }
       frames->append(thisFrame);
    }
    inFile->close();
    delete inFile;
    return true;
}

bool FrameFileIO::isLawicelFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    try
    {
        while (!inFile->atEnd() && lineCounter < 100) {
            lineCounter++;

            line = inFile->readLine().toUpper();
            if (line.length() > 4 && !line.startsWith("S"))
            {
                int ID = line.mid(0, 3).toInt(nullptr, 16);
                if (ID > 0 && ID < 0x800)
                {
                    line.remove(0, 3);
                    int len = line.length() / 2;
                    if (len > -1 && len < 9) isMatch = true;
                }
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch;
}

/*Example line:
1D5210000000000E0D7
The first three digits are the ID, all bytes are then two hex digits after that. So, the length is determined by line length
Skip all lines that start with an S
*/
bool FrameFileIO::loadLawicelFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    bool foundErrors = false;
    quint64 timeStamp = 0;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine().simplified();
        if (line.length() > 4 && !line.startsWith("S"))
        {
            thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp += 100));
            thisFrame.setFrameId( line.mid(0, 3).toInt(nullptr, 16) );
            thisFrame.setExtendedFrameFormat(false);
            thisFrame.isReceived = true;
            thisFrame.setFrameType(QCanBusFrame::DataFrame);
            thisFrame.bus = 0;
            line.remove(0, 3);
            int numBytes = line.length() / 2;
            if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
            if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
            QByteArray bytes(numBytes, 0);
            for (int d = 0; d < numBytes; d++)
            {
                bytes[d] = static_cast<char>(line.mid(d * 2, 2).toInt(nullptr, 16));
            }
            thisFrame.setPayload(bytes);
            frames->append(thisFrame);
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::isKvaserFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        line = inFile->readLine().simplified().toUpper();
        if (!line.contains("CHN")) isMatch = false;
        if (!line.contains("FLG")) isMatch = false;
        if (!line.contains("D0")) isMatch = false;

        if (inFile->atEnd()) isMatch = false;

        while (!inFile->atEnd() && lineCounter < 10) {
            lineCounter++;

            line = inFile->readLine().toUpper();

            if (line.length() > 70) {
                recordsSeen++; //this line looks like a record of this format
                //Chn Identifier Flg   DLC  D0...1...2...3...4...5...6..D7       Time     Dir
                // 0    000000AD         8  FF  FF  00  00  00  00  00  00     154.266550 R
                int len = line.mid(21, 3).simplified().toInt();
                if (len > 8 || len < 0) isMatch = false;
            }
            else isMatch = false;
        }
    }
    catch (...)
    {
        isMatch = false;
    }
    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

//Chn Identifier Flg   DLC  D0...1...2...3...4...5...6..D7       Time     Dir
// 0    000000AD         8  FF  FF  00  00  00  00  00  00     154.266550 R
bool FrameFileIO::loadKvaserFile(QString filename, QVector<CANFrame> *frames, bool useHex)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    int lineCounter = 0;
    int base = 10;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (useHex) base = 16;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    //ignore header
    line = inFile->readLine().simplified().toUpper();

    if (inFile->atEnd()) foundErrors = true;

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        line = inFile->readLine().toUpper();

        qDebug() << line.length();

        if (line.length() > 70) {
            //Chn Identifier Flg   DLC  D0...1...2...3...4...5...6..D7       Time     Dir
            // 0    000000AD         8  FF  FF  00  00  00  00  00  00     154.266550 R
            thisFrame.bus = line.mid(0,3).simplified().toInt();
            thisFrame.setFrameId(line.mid(4,10).simplified().toInt(nullptr, base));
            if (thisFrame.frameId() > 0x7FF) thisFrame.setExtendedFrameFormat(true);
                else thisFrame.setExtendedFrameFormat(false);
            thisFrame.setFrameType(QCanBusFrame::DataFrame);
            int numBytes = line.mid(21, 3).simplified().toInt();
            if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
            if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
            QByteArray bytes(numBytes, 0);
            for (int i = 0; i < numBytes; i++) {
                bytes[i] = line.mid(25 + i * 4, 3).simplified().toInt(nullptr, base);
            }
            thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, line.mid(57, 14).simplified().toDouble() * 1000000));
            if (line.mid(72, 1).toUpper() == "R") thisFrame.isReceived = true;
                else thisFrame.isReceived = false;
            thisFrame.setPayload(bytes);
            frames->append(thisFrame);
        }
        //else foundErrors = true;
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::isCabanaFile(QString filename)
{
    /* An empty or header-only file used to match every one of these probes, because the flag
     * starts true and is only cleared by contrary evidence. Autodetect then picked whichever
     * format happened to be tried first. Requiring at least one record that actually parsed
     * is what makes a probe mean something. */
    int recordsSeen = 0;
    QFile *inFile = new QFile(filename);
    QByteArray line;
    int lineCounter = 0;
    bool isMatch = true;

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }
    try
    {
        line = inFile->readLine().toUpper(); //read out the header first and discard it.
        if (!line.contains("TIME")) isMatch = false;
        if (!line.contains("ADDR")) isMatch = false;

        while (!inFile->atEnd() || lineCounter < 100) {
            lineCounter++;

            line = inFile->readLine().simplified();
            if (line.length() > 2)
            {
                recordsSeen++; //this line looks like a record of this format
                QList<QByteArray> tokens = line.split(',');
                if (tokens.length() >= 3 && tokens.length() < 5)
                {
                    int ID = tok(tokens, 1).toInt();
                    if (ID < 1 || ID > 0x1FFFFFFF) isMatch = false;
                }
                else isMatch = false;
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch && (recordsSeen > 0);
}

//Cabana uses a CSV file with four columns
//time,addr,bus,data
//time is in seconds, with quite a bit of resolution after the decimal point. Does not start at 0, probably time-since-boot?
//addr is the arbitrarion ID in decimal, not hex
//bus is which CAN bus this was captured on
//data is the data in hex
//There also may or may not be some blank lines in between the csv column headers and the beginning of data.
bool FrameFileIO::loadCabanaFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray line;
    bool timeStampBaseSet = false;
    uint64_t timeStampBase = 0;
    uint64_t lastTimeStamp = 0;
    int lineCounter = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        delete inFile;
        return false;
    }

    line = inFile->readLine().toUpper(); //read out the header first and discard it.

    while (!inFile->atEnd()) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        line = inFile->readLine().simplified();
        if (line.length() > 2)
        {
            QList<QByteArray> tokens = line.split(',');
            if (tokens.length() >= 3)
            {
                if (tok(tokens, 0).length() > 1)
                {
                    double temp = tok(tokens, 0).toDouble();
                    temp = temp * 1000000;

                    if(!timeStampBaseSet)
                    {
                        timeStampBase = (uint64_t)(temp);
                        timeStampBaseSet = true;
                    }

                    if(timeStampBaseSet) {
                        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, ((uint64_t)(temp) - timeStampBase)));
                        lastTimeStamp = thisFrame.timeStamp().microSeconds();
                    } else {
                        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, (lastTimeStamp + 1)));
                        lastTimeStamp = thisFrame.timeStamp().microSeconds();
                    }

                }
                else
                {
                    thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, (lastTimeStamp + 1)));
                    lastTimeStamp = thisFrame.timeStamp().microSeconds();
                }

                thisFrame.setFrameId(tok(tokens, 1).toInt());
                if (thisFrame.frameId() > 0x7ff) thisFrame.setExtendedFrameFormat(true);
                    else thisFrame.setExtendedFrameFormat(false);

                thisFrame.setFrameType(QCanBusFrame::DataFrame);

                thisFrame.isReceived = true;
                thisFrame.bus = tok(tokens, 2).toInt();
                QByteArray bytes(8,0);
                {
                    unsigned long long int tempData = tok(tokens, 3).toULongLong(nullptr, 16);
                    bytes[0] = ((tempData >> 56) & 0xFF);
                    bytes[1] = ((tempData >> 48) & 0xFF);
                    bytes[2] = ((tempData >> 40) & 0xFF);
                    bytes[3] = ((tempData >> 32) & 0xFF);
                    bytes[4] = ((tempData >> 24) & 0xFF);
                    bytes[5] = ((tempData >> 16) & 0xFF);
                    bytes[6] = ((tempData >> 8) & 0xFF);
                    bytes[7] = (tempData & 0xFF);
                }
                
                // Shift the bytes back correctly so we have a frame that is the proper length
                unsigned int framelength = qMin(static_cast<unsigned int>(tok(tokens, 3).length() / 2), 8u);
                QByteArray finalbytes(framelength,0);
                uint8_t bytes_shifted_by = 8 - framelength;
                for (unsigned int j = 0; j < framelength; j++)
                {
                    finalbytes[j] = bytes[j + bytes_shifted_by];
                }
                
                thisFrame.setPayload(finalbytes);
                frames->append(thisFrame);
            }
            else foundErrors = true;
        }
    }
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::saveCabanaFile(QString filename, const QVector<CANFrame>* frames)
{
    QFile *outFile = new QFile(filename);
    int lineCounter = 0;

    const unsigned char *data;
    int dataLen;
    const CANFrame *frame;

    if (!outFile->open(QIODevice::WriteOnly | QIODevice::Text))
    {
        delete outFile;
        return false;
    }
    
    outFile->write("time,addr,bus,data");
    outFile->write("\n");

    for (int c = 0; c < frames->count(); c++)
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        frame = &frames->at(c);
        data = reinterpret_cast<const unsigned char *>(frame->payload().constData());
        dataLen = frame->payload().size();

        double tempTimeStamp = frame->timeStamp().microSeconds();
        tempTimeStamp /= 1000000;

        outFile->write(QString::number(tempTimeStamp, 'f').toUtf8());
        outFile->write(".0");
        outFile->putChar(44);

        outFile->write(QString::number(frame->frameId(), 10).toUpper().toUtf8());
        outFile->putChar(44);

        outFile->write(QString::number(frame->bus).toUtf8());
        outFile->putChar(44);

        for (int temp = 0; temp < 8; temp++)
        {
            if (temp < dataLen)
                outFile->write(QString::number(data[temp], 16).toUpper().rightJustified(2, '0').toUtf8());
            else
                outFile->write("00");
        }

        outFile->write("\n");

    }
    outFile->close();
    delete outFile;
    return true;
}

bool FrameFileIO::isTeslaAPFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    QByteArray data;
    bool isValidFile = true;
    TeslaAPCANRecord record;

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }

    //an empty file is not a Tesla AP log, and neither is one that holds no whole records
    int recordsSeen = 0;

    while (!inFile->atEnd())
    {
        memset(&record, 0, sizeof(TeslaAPCANRecord));
        /* Records are fixed size. A partial one at the end means this isn't the format (and used
         * to leave the tail of the struct holding whatever was on the stack). */
        if (inFile->read((char *)&record, sizeof(TeslaAPCANRecord)) != (qint64)sizeof(TeslaAPCANRecord))
        {
            isValidFile = false;
            break;
        }
        if (record.id > 0x7FF) isValidFile = false;
        if ((record.ctr >> 4) > 8) isValidFile = false;
        if ((record.ctr & 0xF) > 6) isValidFile = false;
        recordsSeen++;
    }

    inFile->close();
    delete inFile;
    return isValidFile && (recordsSeen > 0);
}

bool FrameFileIO::loadTeslaAPFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    CANFrame thisFrame;
    int lineCounter = 0;
    QByteArray data;
    //int timeOffset = 0;
    //int64_t lastTimeStamp = 0;
    bool foundErrors = false;
    thisFrame.setFrameType(QCanBusFrame::DataFrame);
    TeslaAPCANRecord record;

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }

    while (!inFile->atEnd())
    {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }

        /* A file whose length isn't a whole number of records leaves the tail of this struct
         * holding whatever was on the stack, so stop rather than decode garbage. */
        memset(&record, 0, sizeof(TeslaAPCANRecord));
        if (inFile->read((char *)&record, sizeof(TeslaAPCANRecord)) != (qint64)sizeof(TeslaAPCANRecord))
        {
            foundErrors = true;
            break;
        }

        thisFrame.isReceived = true;
        thisFrame.setExtendedFrameFormat(false); //format is incapable of extended frames
        thisFrame.setFrameType(QCanBusFrame::DataFrame);
        qint64 tempStamp;
        tempStamp = record.sec * 1000000 + (record.nano/1000);
        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, tempStamp));
        thisFrame.setFrameId(record.id);
        int numBytes = (record.ctr >> 4);
        thisFrame.bus = (record.ctr & 0xF);
        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
        QByteArray bytes(numBytes, 0);

        if (numBytes <= 8)
        {
            for (int d = 0; d < numBytes; d++) bytes[d] = record.data[d];
            thisFrame.setPayload(bytes);
            frames->append(thisFrame);
        }
        else foundErrors = true;
    }

    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::isCLX000File(QString filename) {
    std::unique_ptr<QFile> inFile = std::unique_ptr<QFile>(new QFile(filename));

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qDebug() << "Could not open the file!";
        return false;
    }

    QTextStream fileStream(inFile.get());
    //bool foundErrors = false;

    // Contains 16 lines of header prior to (potential) data.
    QString headerLine;
    headerLine = fileStream.readLine();
    if(!headerLine.startsWith("# Logger type: ")) {
        qDebug() << "Not the correct first header line:" << headerLine;
        return false;
    }

    // Skip to next usable field.
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();

    // Extract base time.
    headerLine = fileStream.readLine();
    if(!headerLine.startsWith("# Time: ")) {
        qDebug() << "Not the correct start time:" << headerLine;
        return false;
    }
    headerLine = headerLine.right(15);

    QDateTime startDate = QDateTime::fromString(headerLine, "yyyyMMddThhmmss");
    if(!startDate.isValid()) {
        qDebug() << "Could not parse " << headerLine << "using \"yyyyMMddThhmmss\" as format string";
        return false;
    }

    QString const validSeparators(" -~");

    // Decode separators and format for later decoding.
    headerLine = fileStream.readLine();
    QString const valueSeparatorPattern = "# Value separator: \"(?<valueSeparator>[" + validSeparators + "])\"";
    QRegularExpression valueSeparatorRegEx(valueSeparatorPattern);
    auto matchValueSeparator = valueSeparatorRegEx.match(headerLine);
    if(!matchValueSeparator.hasMatch()) {
        qDebug() << "Could not decode value separator" << headerLine << "using pattern" << valueSeparatorPattern;
        return false;
    }
    QChar valueSeparator = matchValueSeparator.captured("valueSeparator").front();

    headerLine = fileStream.readLine();
    QString const timeFormatPattern = "# Time format: (?<timeFormat>\\d)";
    QRegularExpression timeFormatRegEx(timeFormatPattern);
    auto matchTimeFormat = timeFormatRegEx.match(headerLine);
    if(!matchTimeFormat.hasMatch()) {
        qDebug() << "Could not decode time format" << headerLine << "using pattern" << timeFormatPattern;
        return false;
    }
    //auto timeFormat = matchTimeFormat.captured("timeFormat").front().digitValue();

    headerLine = fileStream.readLine();
    QString const timeSeparatorPattern = "# Time separator: \"(?<timeSeparator>[" + validSeparators + "]?)\"";
    QRegularExpression timeSeparatorRegEx(timeSeparatorPattern);
    auto matchTimeSeparator = timeSeparatorRegEx.match(headerLine);
    if( !matchTimeSeparator.hasMatch()) {
        qDebug() << "Could not decode time format" << headerLine << "using pattern" << timeSeparatorPattern;
        return false;
    }
    //QChar timeSeparator = matchTimeSeparator.captured("timeSeparator").front();

    headerLine = fileStream.readLine();
    QString const timeSeparatorMsPattern = "# Time separator ms: \"(?<timeSeparatorMs>[" + validSeparators + "]?)\"";
    QRegularExpression timeSeparatorMsRegEx(timeSeparatorMsPattern);
    auto matchTimeSeparatorMs = timeSeparatorMsRegEx.match(headerLine);
    if( !matchTimeSeparatorMs.hasMatch()) {
        qDebug() << "Could not decode time format ms" << headerLine << "using pattern" << timeSeparatorMsPattern;
        return false;
    }
    //QChar timeSeparatorMs = matchTimeSeparatorMs.captured("timeSeparatorMs").front();

    headerLine = fileStream.readLine();
    QString const dateSeparatorPattern = "# Date separator: \"(?<dateSeparator>[" + validSeparators + "]?)\"";
    QRegularExpression dateSeparatorRegEx(dateSeparatorPattern);
    auto matchDateSeparator = dateSeparatorRegEx.match(headerLine);
    if( !matchDateSeparator.hasMatch()) {
        qDebug() << "Could not decode time format ms" << headerLine << "using pattern" << dateSeparatorPattern;
        return false;
    }
    //QChar dateSeparator = matchDateSeparator.captured("dateSeparator").front();

    headerLine = fileStream.readLine();
    QString const timeDateSeparatorPattern = "# Time and date separator: \"(?<timeDateSeparator>[" + validSeparators + "]?)\"";
    QRegularExpression timeDateSeparatorRegEx(timeDateSeparatorPattern);
    auto matchTimeDateSeparator = timeDateSeparatorRegEx.match(headerLine);
    if( !matchTimeDateSeparator.hasMatch()) {
        qDebug() << "Could not decode time format ms" << headerLine << "using pattern" << timeDateSeparatorPattern;
        return false;
    }
    //QChar timeDateSeparator = matchTimeDateSeparator.captured("timeDateSeparator").front();

    // Skip remaining header lines.
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();

    // Decode which fields are present.
    headerLine = fileStream.readLine();
    auto const presentFields = headerLine.split(valueSeparator);
    QStringList const validStrings = {"Timestamp", "Type", "ID", "Length", "Data"};

    if(!std::all_of(
        presentFields.cbegin(),
        presentFields.cend(),
        [&validStrings](QString const& entry){return validStrings.contains(entry);})
        ) {
        return false;
    }

    return true;
}

bool FrameFileIO::loadCLX000File(QString filename, QVector<CANFrame>* frames) {
    std::unique_ptr<QFile> inFile = std::unique_ptr<QFile>(new QFile(filename));

    if (!inFile->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qDebug() << "Could not open the file!";
        return false;
    }

    QTextStream fileStream(inFile.get());
    bool foundErrors = false;

    // Contains 16 lines of header prior to (potential) data.
    QString headerLine;
    headerLine = fileStream.readLine();
    if(!headerLine.startsWith("# Logger type: ")) {
        qDebug() << "Not the correct first header line:" << headerLine;
        return false;
    }

    // Skip to next usable field.
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();

    // Extract base time.
    headerLine = fileStream.readLine();
    if(!headerLine.startsWith("# Time: ")) {
        qDebug() << "Not the correct start time:" << headerLine;
        return false;
    }
    headerLine = headerLine.right(15);

    QDateTime startDate = QDateTime::fromString(headerLine, "yyyyMMddThhmmss");
    if(!startDate.isValid()) {
        qDebug() << "Could not parse " << headerLine << "using \"yyyyMMddThhmmss\" as format string";
        return false;
    }

    QString const validSeparators(" -~;");

    // Decode separators and format for later decoding.
    headerLine = fileStream.readLine();
    QString const valueSeparatorPattern = "# Value separator: \"(?<valueSeparator>[" + validSeparators + "])\"";
    QRegularExpression valueSeparatorRegEx(valueSeparatorPattern);
    auto matchValueSeparator = valueSeparatorRegEx.match(headerLine);
    if(!matchValueSeparator.hasMatch()) {
        qDebug() << "Could not decode value separator" << headerLine << "using pattern" << valueSeparatorPattern;
        return false;
    }
    QChar valueSeparator = matchValueSeparator.captured("valueSeparator").front();

    headerLine = fileStream.readLine();
    QString const timeFormatPattern = "# Time format: (?<timeFormat>\\d)";
    QRegularExpression timeFormatRegEx(timeFormatPattern);
    auto matchTimeFormat = timeFormatRegEx.match(headerLine);
    if(!matchTimeFormat.hasMatch()) {
        qDebug() << "Could not decode time format" << headerLine << "using pattern" << timeFormatPattern;
        return false;
    }
    auto timeFormat = matchTimeFormat.captured("timeFormat").front().digitValue();

    headerLine = fileStream.readLine();
    QString const timeSeparatorPattern = "# Time separator: \"(?<timeSeparator>[" + validSeparators + "]?)\"";
    QRegularExpression timeSeparatorRegEx(timeSeparatorPattern);
    auto matchTimeSeparator = timeSeparatorRegEx.match(headerLine);
    if( !matchTimeSeparator.hasMatch()) {
        qDebug() << "Could not decode time format" << headerLine << "using pattern" << timeSeparatorPattern;
        return false;
    }
    QChar timeSeparator = matchTimeSeparator.captured("timeSeparator").front();

    headerLine = fileStream.readLine();
    QString const timeSeparatorMsPattern = "# Time separator ms: \"(?<timeSeparatorMs>[" + validSeparators + "]?)\"";
    QRegularExpression timeSeparatorMsRegEx(timeSeparatorMsPattern);
    auto matchTimeSeparatorMs = timeSeparatorMsRegEx.match(headerLine);
    if( !matchTimeSeparatorMs.hasMatch()) {
        qDebug() << "Could not decode time format ms" << headerLine << "using pattern" << timeSeparatorMsPattern;
        return false;
    }
    QChar timeSeparatorMs = matchTimeSeparatorMs.captured("timeSeparatorMs").front();

    headerLine = fileStream.readLine();
    QString const dateSeparatorPattern = "# Date separator: \"(?<dateSeparator>[" + validSeparators + "]?)\"";
    QRegularExpression dateSeparatorRegEx(dateSeparatorPattern);
    auto matchDateSeparator = dateSeparatorRegEx.match(headerLine);
    if( !matchDateSeparator.hasMatch()) {
        qDebug() << "Could not decode time format ms" << headerLine << "using pattern" << dateSeparatorPattern;
        return false;
    }
    QChar dateSeparator = matchDateSeparator.captured("dateSeparator").front();

    headerLine = fileStream.readLine();
    QString const timeDateSeparatorPattern = "# Time and date separator: \"(?<timeDateSeparator>[" + validSeparators + "]?)\"";
    QRegularExpression timeDateSeparatorRegEx(timeDateSeparatorPattern);
    auto matchTimeDateSeparator = timeDateSeparatorRegEx.match(headerLine);
    if( !matchTimeDateSeparator.hasMatch()) {
        qDebug() << "Could not decode time format ms" << headerLine << "using pattern" << timeDateSeparatorPattern;
        return false;
    }
    QChar timeDateSeparator = matchTimeDateSeparator.captured("timeDateSeparator").front();

    // Skip remaining header lines.
    fileStream.readLine();
    fileStream.readLine();
    fileStream.readLine();

    // Decode which fields are present.
    headerLine = fileStream.readLine();
    auto const presentFields = headerLine.split(valueSeparator);
    QStringList const validStrings = {"Timestamp", "Type", "ID", "Length", "Data"};

    if(!std::all_of(
        presentFields.cbegin(),
        presentFields.cend(),
        [&validStrings](QString const& entry){return validStrings.contains(entry);})
        ) {
        return false;
    }

#ifdef QT_DEBUG
    qDebug() << "Found CLX000 file";
    qDebug() << "Base time:" << startDate;
    qDebug() << "Time format:" << timeFormat;
    qDebug() << "Value separator:" << valueSeparator;
    qDebug() << "Time separator:" << timeSeparator;
    qDebug() << "Time separator ms:" << timeSeparatorMs;
    qDebug() << "Date separator:" << dateSeparator;
    qDebug() << "Time and date separator:" << timeDateSeparator;
    qDebug() << "Found" << presentFields;
#endif

    // Prepare regex.
    QString pattern = "";

    if(presentFields.contains("Timestamp")) {
        switch (timeFormat) {
            case 6: {
                // Handle year.
                pattern += "(?<year>\\d\\d\\d\\d)";

                if (dateSeparator != '\0') {
                    pattern += dateSeparator;
                }

                // Fallthrough
                [[fallthrough]];
            }
            case 5: {
                // Handle month.
                pattern += "(?<month>\\d\\d)";

                if (dateSeparator != '\0') {
                    pattern += dateSeparator;
                }

                // Fallthrough
                [[fallthrough]];
            }
            case 4: {
                // Handle day.
                pattern += "(?<day>\\d\\d)";

                if (timeDateSeparator != '\0') {
                    pattern += timeDateSeparator;
                }

                // Fallthrough
                [[fallthrough]];
            }
            case 3: {
                // Handle hours.
                pattern += "(?<hours>\\d\\d)";

                if (timeSeparator != '\0') {
                    pattern += timeSeparator;
                }

                // Fallthrough
                [[fallthrough]];
            }
            case 2: {
                // Handle minutes.
                pattern += "(?<minutes>\\d\\d)";

                if (timeSeparator != '\0') {
                    pattern += timeSeparator;
                }

                // Fallthrough
                [[fallthrough]];
            }
            case 1: {
                // Handle seconds.
                pattern += "(?<seconds>\\d\\d)";

                if (timeSeparatorMs != '\0') {
                    pattern += timeSeparatorMs;
                }

                // Fallthrough
                [[fallthrough]];
            }
            case 0: {
                // Handle milliseconds.
                pattern += "(?<ms>\\d\\d\\d)";
                break;
            }
            default:
                qDebug() << "Unsupported time format" << timeFormat;
                return false;
        }

        pattern += valueSeparator;
    }
    if(presentFields.contains("Type")) {
        pattern += "(?<type>\\d)";
        pattern += valueSeparator;
    }
    if(presentFields.contains("ID")) {
        pattern += "(?<id>[a-fA-F\\d]{1,8})";
        pattern += valueSeparator;
    }
    if(presentFields.contains("Length")) {
        pattern += "(?<length>\\d)";
        pattern += valueSeparator;
    }
    if(presentFields.contains("Data")) {
        pattern += "(?<data>([a-fA-F\\d]{2}){0,64})";
    }

    QRegularExpression re(pattern);
    re.optimize();

    // Parse records.
    QString recordLine;
    CANFrame currentFrame;
    unsigned lineCounter = 0;

    while(fileStream.readLineInto(&recordLine)) {
        auto res = re.match(recordLine);

        if(res.hasMatch()) {
            QDateTime currentTime = startDate;

            currentFrame.setFrameType(QCanBusFrame::DataFrame);
            currentFrame.bus = 0;

            //currentTime is already initialized with startDate so it already has year,month,etc filled out.
            //For each timestamp on the line we need to figure out how it differs from the already set time
            //and move the timestamp accordingly.
            if (res.captured("year").length() > 0)
            {
                //for all of these, only add the difference not the whole value!
                currentTime = currentTime.addYears(res.captured("year").toUInt() - startDate.date().year());
            }

            if (res.captured("month").length() > 0)
            {
                currentTime = currentTime.addMonths(res.captured("month").toUInt() - startDate.date().month());
            }

            if (res.captured("day").length() > 0)
            {
                currentTime = currentTime.addMonths(res.captured("day").toUInt() - startDate.date().day());
            }

            unsigned int seconds = res.captured("hours").toUInt() * 60 * 60 + res.captured("minutes").toUInt() * 60 +
                    res.captured("seconds").toUInt() - (startDate.time().msecsSinceStartOfDay() / 1000);

            currentTime = currentTime.addSecs(seconds);
            currentTime = currentTime.addMSecs(res.captured("ms").toUInt() - (startDate.time().msecsSinceStartOfDay() % 1000));

            //time is stored in microseconds so we need to get the timestamp as milliseconds since the epoch
            //then multiplyby 1000 to get microseconds since the epoch.
            currentFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, currentTime.toMSecsSinceEpoch() * 1000));

            if(res.captured("type").length() != 0) {
                auto frameType = res.captured("type").toUInt();

                currentFrame.isReceived = !(frameType & 0x08);
                currentFrame.setExtendedFrameFormat(frameType & 0x01);
            }

            if(res.captured("id").length() != 0) {
                auto frameID = res.captured("id").toULong(nullptr, 16);
                currentFrame.setFrameId(frameID);

                if(res.captured("type").length() == 0) {
                    currentFrame.setExtendedFrameFormat(frameID > 0x7FFu);
                }
            }

            if(res.captured("data").length() != 0) {
                // Ensure field is valid.
                if(res.captured("data").length() % 2 != 0) {
                    qDebug() << "Could not decode data field, un-even number of bytes";
                    continue;
                }

                currentFrame.setPayload(QByteArray::fromHex(res.captured("data").toLatin1()));
            } else {
                currentFrame.setPayload(QByteArray());
            }

            frames->append(currentFrame);
        } else {
            qDebug() << "Could not parse:" << recordLine;
        }

        if(++lineCounter >= 100) {
            qApp->processEvents();
            lineCounter = 0;
        }
    }

    return !foundErrors;
}

bool FrameFileIO::isCANServerFile(QString filename)
{
    QFile *inFile = new QFile(filename);
    QByteArray headerData;
    bool isMatch = false;

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }
    try
    {
        //Read the first 20 bytes from the file to check for the matching signature
        headerData = inFile->read(22);

        //qDebug() << "header.length: " << headerData.length();

        if (headerData.length() == 22)
        {
            //qDebug() << "header: " << headerData;
            //We have enough bytes to make up our header.  Lets check if it matches
            if (headerData == "CANSERVER_v2_CANSERVER" || headerData == "CANSERVER_v3_CANSERVER")
            {
                isMatch = true;
            }
        }
    }
    catch (...)
    {
        isMatch = false;
    }

    inFile->close();
    delete inFile;
    return isMatch;
}

bool FrameFileIO::loadCANServerFile(QString filename, QVector<CANFrame>* frames)
{
    QFile *inFile = new QFile(filename);
    
    union framedata_U
    {
        char data[8];
        std::uint64_t u64;
    };

    framedata_U framedata;

    uint64_t timeStampBase = 0;
    
    int frameCounter = 0;
    bool foundErrors = false;

    if (!inFile->open(QIODevice::ReadOnly))
    {
        delete inFile;
        return false;
    }

    //Skip the header

    bool fileIsGood = false;
    uint8_t logVersion = 1;
    QByteArray headerData = inFile->read(22);
    if (headerData.length() == 22)
    {
        //qDebug() << "header: " << headerData;
        //We have enough bytes to make up our header.  Lets check if it matches
        if (headerData == "CANSERVER_v2_CANSERVER")
        {
            logVersion = 1;
            fileIsGood = true;
        }
        else if (headerData == "CANSERVER_v3_CANSERVER")
        {
            logVersion = 2;
            fileIsGood = true;
        }
    }

    if (fileIsGood)
    {
        //uint64_t lastFrameTime = 0;
        
        uint8_t data[1];
        while (!inFile->atEnd())
        {
            inFile->read((char*)&data, 1);

            if (data[0] == 'C')
            {
                //We might have a new header here (if files were just concatenated together)
                //Check to see if we have our full signature
                qint64 originalPos = inFile->pos();

                QByteArray possibleHeaderData = inFile->read(21);
                if (possibleHeaderData.length() == 21)
                {
                    if (possibleHeaderData == "ANSERVER_v2_CANSERVER" )
                    {
                        //We found another header (in this case a version 1 format).  Lets just ignore things and move on
                        logVersion = 1;
                    }
                    else if (possibleHeaderData == "ANSERVER_v3_CANSERVER" )
                    {
                        //We found another header (in this case a version 2 format).  Lets just ignore things and move on
                        logVersion = 2;
                    }
                    else
                    {
                        //Hmm.  header wasn't right.  Just move the file pointer back and keep processing
                        inFile->seek(originalPos);
                    }
                }
            }
            else if ((logVersion == 1 && data[0] == 0xCD) || (logVersion == 2 && data[0] == 0xD0))
            {
                //Log mark message (the same format in v1 or v2.  Just a different identifier byte)

                //Read in the size of the mark
                uint8_t markSize[1] = {0}; //a short read would otherwise leave this uninitialized
                if (inFile->read((char*)&markSize, 1) != 1) break;

                //Read in the mark message
                QByteArray markData = inFile->read(markSize[0]);
                
                /*
                 Log Marks aren't yet supported by SavvyCAN
                 
                //Add this log mark to the list of frames so that it shows up
                CANFrame markFrame;
                markFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, lastFrameTime));
                
                markFrame.isMark = true;
                markFrame.markMessage = QString(markData);
                
                frames->append(markFrame);
                 */
            }
            else if ((logVersion == 1 && data[0] == 0xCE) || (logVersion == 2 && data[0] == 0xA0))
            {
                //Timesync message (v1 log format)
                framedata_U timesyncvalue;
                ::memset(timesyncvalue.data, 0, sizeof(timesyncvalue.data));
                inFile->read(timesyncvalue.data, 8);
                
                //This data is a uint64_t that tells us the current file time in us
                //qDebug() << "Found a time sync message: " << timesyncvalue.u64;
                timeStampBase = timesyncvalue.u64;
            }
            else if ((logVersion == 1 && data[0] == 0xCF) || (logVersion == 2 && (data[0] & 0xF0) == 0xB0))
            {
                // Can frame format (either a v1 or a v2)
                if (frameCounter++ > 10000)
                {
                    qApp->processEvents();
                    frameCounter = 0;
                }

                //a truncated file would otherwise leave part of this reading stale stack bytes
                uint8_t frameheaderdata[5] = {0, 0, 0, 0, 0};
                if (inFile->read((char*)frameheaderdata, 5) != 5) break;

                uint32_t frametimeoffset = 0;
                if (logVersion == 1)
                {
                    //The frame time offset is how long since the last time sync message (now in ms) this frame is
                    frametimeoffset = ((uint16_t)frameheaderdata[1] << 8) | frameheaderdata[0];
                    frametimeoffset *= 1000;
                }
                else if (logVersion == 2)
                {
                    frametimeoffset = (data[0] & 0x0F) + (frameheaderdata[0] << 4) + (frameheaderdata[1] << 12) + (((frameheaderdata[2] & 0xF8) >> 3) << 20);
                }

                uint16_t messageId = 0;
                if (logVersion == 1)
                {
                    messageId = ((uint16_t)frameheaderdata[3] << 8) | frameheaderdata[2];
                }
                else if (logVersion == 2)
                {
                    messageId = ((frameheaderdata[2] & 0x07) << 8) + (frameheaderdata[3] & 0xFF);
                }

                uint8_t framelength = (frameheaderdata[4] & 0x0F);
                uint8_t busid = (frameheaderdata[4] & 0xF0) >> 4;

                framelength = framelength > 8 ? 8 : framelength;

                //Now that we have a length lets read those bytes
                ::memset(framedata.data, 0, sizeof(framedata.data));

                if (framelength > 0)
                {
                    inFile->read(framedata.data, framelength);
                }

                //Setup the frame object and populate it
                CANFrame thisFrame;
                thisFrame.setFrameType(QCanBusFrame::DataFrame);

                thisFrame.setFrameId(messageId);
                thisFrame.isReceived = true;
                thisFrame.bus = busid;

                uint64_t frameTime = timeStampBase;
                uint64_t frameoffset = frametimeoffset;

                frameTime += frameoffset;
                thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, frameTime));

                QByteArray bytes(framelength,0);
                for (int i = 0; i < framelength; i++)
                {
                    bytes[i] = ((framedata.u64 >> (i*8)) & 0xFF);
                }
                
                thisFrame.setPayload(bytes);
                frames->append(thisFrame);
            }
        }
    }
    else
    {
        foundErrors = true;
    }
    
    inFile->close();
    delete inFile;
    return !foundErrors;
}

bool FrameFileIO::loadWiresharkFile(QString filename, QVector<CANFrame>* frames)
{
    pcap_t *pcap_data_file;
    CANFrame thisFrame;
    long long startTimestamp = 0;
    long long timeStamp;
    int lineCounter = 0;
    bool foundErrors = false;
    pcap_pkthdr    packetHeader;
	const char     *packetData = NULL;
	char errbuf[PCAP_ERRBUF_SIZE];

    thisFrame.setFrameType(QCanBusFrame::DataFrame);
    
    QByteArray ba = filename.toLocal8Bit();

    pcap_data_file = pcap_open_offline(ba.data(), errbuf, PCAP_LINKTYPE_ANY);
	if (!pcap_data_file) {
		return false;
	}

    packetData = (const char*)pcap_next(pcap_data_file, &packetHeader);

    while (packetData) {
        lineCounter++;
        if (lineCounter > 100)
        {
            qApp->processEvents();
            lineCounter = 0;
        }
        
        /* Everything below reads at fixed offsets into the captured packet. A short capture (a
         * truncated file, or a capture of some other protocol) would otherwise decode whatever
         * happened to be left in the shared buffer from the previous packet. */
        if (packetHeader.caplen < 24)
        {
            foundErrors = true;
            packetData = (const char*)pcap_next(pcap_data_file, &packetHeader);
            continue;
        }

        timeStamp = packetHeader.ts.tv_sec * 1000000 + packetHeader.ts.tv_usec;
        if (0 == startTimestamp)
        {
            startTimestamp = timeStamp;
        }

        timeStamp -= startTimestamp;

        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));
        thisFrame.isReceived = true; // TODO: check if tx detection is possible
            
        thisFrame.setFrameType(QCanBusFrame::DataFrame);
        if ((0x80 & *(packetData+19)))  {
            thisFrame.setExtendedFrameFormat(true);
            thisFrame.setFrameId((0x3f & *(packetData+19))<<24 | (0xff & *(packetData+18)) << 16 | (0xff & *(packetData+17)) << 8 | (0xff & *(packetData+16)));
        } else {
            thisFrame.setExtendedFrameFormat(false);
            thisFrame.setFrameId((0xff & *(packetData+17)) << 8 | (0xff & *(packetData+16)));
        }
        thisFrame.bus = 0;
        int numBytes = *(packetData+20);
        if (numBytes < 0) numBytes = 0; //truncated line - parse fields as empty
        if (numBytes > 64) numBytes = 64; //nothing we load has frames bigger than CAN-FD
        //never read payload the capture doesn't actually contain
        if ((quint32)(24 + numBytes) > packetHeader.caplen) numBytes = (int)packetHeader.caplen - 24;
        if (numBytes < 0) numBytes = 0;
        QByteArray bytes(numBytes, 0);
        if (thisFrame.payload().length() > 8) thisFrame.payload().resize(8);
        for (int d = 0; d < numBytes; d++) 
        { 
            bytes[d] = *(packetData + 24 + d);
        }
        thisFrame.setPayload(bytes);
        frames->append(thisFrame);

        packetData = (const char*)pcap_next(pcap_data_file, &packetHeader);
    }

    pcap_close(pcap_data_file);
	pcap_data_file = NULL;
    
    return !foundErrors;
}

bool FrameFileIO::isWiresharkFile(QString filename)
{
    pcap_t *pcap_data_file;
    char errbuf[PCAP_ERRBUF_SIZE];
    QByteArray ba = filename.toLocal8Bit();

    pcap_data_file = pcap_open_offline(ba.data(), errbuf, PCAP_LINKTYPE_ANY);
	if (!pcap_data_file) {
		return false;
	}

    pcap_close(pcap_data_file);
	pcap_data_file = NULL;

    return true;
}

bool FrameFileIO::loadWiresharkSocketCANFile(QString filename, QVector<CANFrame>* frames)
{
    pcap_t *pcap_data_file;
    CANFrame thisFrame;
    long long startTimestamp = 0;
    long long timeStamp;
    int lineCounter = 0;
    bool foundErrors = false;
    pcap_pkthdr packetHeader;
    const char *packetData = NULL;
    char errbuf[PCAP_ERRBUF_SIZE];

    QByteArray ba = filename.toLocal8Bit();

    pcap_data_file = pcap_open_offline(ba.data(), errbuf, PCAP_LINKTYPE_SOCKETCAN);
    if (!pcap_data_file) {
        return false;
    }

    packetData = (const char*)pcap_next(pcap_data_file, &packetHeader);
    while (packetData) {
        lineCounter++;
        if (lineCounter > 100) {
            qApp->processEvents();
            lineCounter = 0;
        }
        thisFrame.bus = 0;

        /* A SocketCAN capture record is 16 bytes. Anything shorter and the fixed offsets below
         * would decode leftovers from the previous packet in the shared buffer. */
        if (packetHeader.caplen < 16)
        {
            foundErrors = true;
            packetData = (const char*) pcap_next(pcap_data_file, &packetHeader);
            continue;
        }

        // Timestamp
        timeStamp = packetHeader.ts.tv_sec * 1000000 + packetHeader.ts.tv_usec;
        if (0 == startTimestamp) {
            startTimestamp = timeStamp;
        }
        timeStamp -= startTimestamp;
        thisFrame.setTimeStamp(QCanBusFrame::TimeStamp(0, timeStamp));

        // ID and extended frame format
        const quint32 can_id = qFromBigEndian<quint32>(packetData);
        if (can_id & 0x80000000) {
            thisFrame.setExtendedFrameFormat(true);
                thisFrame.setFrameId(0x1fffffff & can_id);
        } else {
            thisFrame.setExtendedFrameFormat(false);
            thisFrame.setFrameId(0x7ff & can_id);
        }

        // Frame type
        if (can_id & 0x20000000U) {
            thisFrame.setFrameType(QCanBusFrame::ErrorFrame);
        } else if (can_id & 0x40000000U) {
            thisFrame.setFrameType(QCanBusFrame::RemoteRequestFrame);
        } else {
            thisFrame.setFrameType(QCanBusFrame::DataFrame);
        }

        // Direction - This isn't actually officially supported, but CAN Bus Debugger device logs set this byte to 1 to indicate a TX frame and 0 for RX
        quint8 direction = (quint8) *(packetData + 6);
        thisFrame.isReceived = (direction != 1);

        // Data
        quint8 numBytes = (quint8) *(packetData + 4);
        if (numBytes > 8) {
            numBytes = 8;
        }
        QByteArray bytes(numBytes, 0);
        for (int d = 0; d < numBytes; d++) {
            bytes[d] = *(packetData + 8 + d);
        }
        thisFrame.setPayload(bytes);
        frames->append(thisFrame);

        packetData = (const char*) pcap_next(pcap_data_file, &packetHeader);
    }
    pcap_close(pcap_data_file);
    pcap_data_file = NULL;
    return !foundErrors;
}

bool FrameFileIO::isWiresharkSocketCANFile(QString filename)
{
    pcap_t *pcap_data_file;
    char errbuf[PCAP_ERRBUF_SIZE];
    QByteArray ba = filename.toLocal8Bit();

    pcap_data_file = pcap_open_offline(ba.data(), errbuf, PCAP_LINKTYPE_SOCKETCAN);
    if (!pcap_data_file) {
        return false;
    }
    pcap_close(pcap_data_file);
    pcap_data_file = NULL;
    return true;
}

//MDF4 needs the mdflib submodule. When it is not built the two entry points below
//return false and every place that offers .mf4 to the user is compiled out as well.

//An MDF file starts with an 8 byte "MDF     " identifier ("UnFinMF " while a logger still has it
//open) followed by the version string. Cheap enough to check before mdflib ever sees the file.
bool FrameFileIO::isMDF4File(QString filename)
{
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 64) return false;
    const QByteArray id = file.read(16);
    if (id.size() < 16) return false;
    if (!id.startsWith("MDF     ") && !id.startsWith("UnFinMF ")) return false;
    return id.mid(8, 2) == "4.";
}

#ifdef MDF4_SUPPORT

namespace {

//SavvyCAN keeps time as TimeStamp(0, total_microseconds), but frames built with
//TimeStamp::fromMicroSeconds() carry whole seconds separately, so always add both halves
qint64 frameTimeUs(const CANFrame &frame)
{
    return frame.timeStamp().seconds() * 1000000LL + frame.timeStamp().microSeconds();
}

/* mdflib opens files from a std::string, which MinGW reads in the ANSI code page, so a non-ASCII
 * character anywhere in the path makes it open (or create) the wrong file. Open the stream from
 * the wide path ourselves instead and hand mdflib the stream. The \\?\ prefix lifts the 260
 * character limit as well. */
std::filesystem::path mdfNativePath(const QString &filename)
{
#ifdef Q_OS_WIN
    QString path = QDir::toNativeSeparators(QFileInfo(filename).absoluteFilePath());
    if (path.startsWith(QLatin1String("\\\\?\\"))) {}
    else if (path.startsWith(QLatin1String("\\\\"))) path = QLatin1String("\\\\?\\UNC\\") + path.mid(2);
    else path = QLatin1String("\\\\?\\") + path;
    return std::filesystem::path(path.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(filename).toStdString());
#endif
}

//mdflib only reports problems through its log, which goes nowhere unless something listens. A
//damaged file can make it complain about every single record, so only pass on the first few.
std::atomic<int> mdfLogBudget{0};

void installMdfLogSink()
{
    static const bool installed = [] {
        mdf::MdfLogStream::SetLogFunction1([](const MdfLocation &, mdf::MdfLogSeverity severity, const std::string &text) {
            if (severity < mdf::MdfLogSeverity::kWarning) return;
            const int left = mdfLogBudget.fetch_sub(1, std::memory_order_relaxed);
            if (left > 0) qWarning() << "mdflib:" << QString::fromStdString(text);
            else if (left == 0) qWarning() << "mdflib: further messages suppressed";
            else mdfLogBudget.store(-1, std::memory_order_relaxed);
        });
        return true;
    }();
    Q_UNUSED(installed);
    mdfLogBudget.store(20, std::memory_order_relaxed);
}

/* mdflib follows the block links in a file without checking them, so a single damaged link (one
 * flipped bit on a logger's SD card is enough) can send it round a loop forever, or spinning on a
 * block it does not expect, with the GUI frozen and no way out. Walk the same lists it is going to
 * walk first and refuse the file if any of them loops, leaves the file or lands on the wrong kind
 * of block. Only metadata is read, so this costs next to nothing even on big logs. */
class Mdf4LinkChecker
{
public:
    explicit Mdf4LinkChecker(QFile &file) : mFile(file), mSize(quint64(file.size())) {}

    bool check()
    {
        QVector<quint64> hd;
        if (!readBlock(64, "##HD", hd) || hd.size() < 5) return false;

        //hd links: DG list, FH list, CH tree, AT list, EV list
        auto dataGroup = [this](const QVector<quint64> &dg) {
            mDataGroup = mCurrent;
            if (dg.size() < 3) return false;
            const QByteArray recordIdSize = readData(1);
            if (recordIdSize.size() != 1) return false;
            mRecordIdSize = quint8(recordIdSize[0]);
            const QByteArray dataId = peekId(dg[2]);
            if (dg[2] != 0 && dataId != "##DT" && dataId != "##DZ" && dataId != "##DV") mListedGroups.insert(mDataGroup);
            if (!walkData(dg[2], true)) return false;
            return walkList(dg[1], "##CG", [this](const QVector<quint64> &cg) {
                if (cg.size() < 5) return false;
                //cg_record_id, cg_cycle_count, cg_flags, cg_path_separator, reserved, cg_data_bytes, cg_inval_bytes
                const QByteArray data = readData(32);
                if (data.size() != 32) return false;
                const quint16 flags = qFromLittleEndian<quint16>(data.constData() + 16);
                const quint64 recordBytes = quint64(qFromLittleEndian<quint32>(data.constData() + 24)) + qFromLittleEndian<quint32>(data.constData() + 28);
                //without a record id and without any bytes, records take no room and mdflib never gets past them
                if ((flags & 0x0001) == 0 && mRecordIdSize == 0 && recordBytes == 0) return false;
                return walkChannels(cg[1], 0) && walkList(cg[4], "##SR", [this](const QVector<quint64> &sr) {
                    //sample reduction data is never read here, so it is only checked for loops
                    return sr.size() < 2 || walkData(sr[1], false);
                });
            });
        };
        return walkList(hd[0], "##DG", dataGroup)
            && walkList(hd[1], "##FH", noChildren)
            && walkHierarchy(hd[2], 0)
            && walkList(hd[3], "##AT", noChildren)
            && walkList(hd[4], "##EV", noChildren);
    }

    //compressed data blocks found on the way, and the data group they belong to
    struct CompressedBlock { quint64 pos; quint64 dataGroup; };
    const QVector<CompressedBlock> &compressedBlocks() const { return mCompressed; }
    //the furthest any block describing the file (rather than holding its data) sits
    quint64 metadataEnd() const { return mMetadataEnd; }
    //data groups whose data is spread over a list of blocks rather than a single one
    const QSet<quint64> &listedGroups() const { return mListedGroups; }

private:
    static constexpr int kMaxBlocks = 1000000;
    static constexpr int kMaxDepth = 64;
    static bool noChildren(const QVector<quint64> &) { return true; }

    QFile &mFile;
    quint64 mSize;
    QSet<quint64> mSeen;
    QSet<quint64> mConversionsOk;    //a conversion may be shared by several channels
    QSet<quint64> mConversionPath;   //but must not lead back to itself
    QSet<quint64> mTextOk;           //names and comments are often shared too
    QSet<quint64> mArraysOk;
    QSet<quint64> mCompressedSeen;
    QSet<quint64> mListedGroups;
    QVector<CompressedBlock> mCompressed;
    quint64 mMetadataEnd = 0;
    quint64 mCurrent = 0;            //block walkList() is visiting
    quint64 mDataGroup = 0;          //data group being walked
    quint64 mDataPos = 0;            //where the data section of the last block read starts
    quint8 mRecordIdSize = 0;
    int mBlocks = 0;

    //id and length of the block at pos, an empty id when there is no block header there
    QByteArray peekHeader(quint64 pos, quint64 *length = nullptr)
    {
        if (++mBlocks > kMaxBlocks || pos < 64 || mSize < 24 || pos > mSize - 24 || !mFile.seek(qint64(pos))) return QByteArray();
        const QByteArray header = mFile.read(24);
        if (header.size() != 24 || !header.startsWith("##")) return QByteArray();
        if (length) *length = qFromLittleEndian<quint64>(header.constData() + 8);
        return header.left(4);
    }

    QByteArray peekId(quint64 pos) { return peekHeader(pos); }

    //bytes from the data section of the block readBlock() read last
    QByteArray readData(int count)
    {
        if (mDataPos + quint64(count) > mSize || !mFile.seek(qint64(mDataPos))) return QByteArray();
        return mFile.read(count);
    }

    /* mdflib reads names and comments up to the length their header claims, one byte at a time and
     * without noticing the end of the file, so a damaged length keeps it busy for ages. Source
     * information blocks carry names of their own. */
    bool checkDescription(quint64 pos, bool nested = false)
    {
        if (pos == 0 || mTextOk.contains(pos)) return true;
        quint64 length = 0;
        const QByteArray id = peekHeader(pos, &length);
        if (id == "##TX" || id == "##MD")
        {
            if (length < 24 || length > mSize - pos) return false;
        }
        else if (id == "##SI" && !nested)
        {
            if (!mFile.seek(qint64(pos + 16))) return false;
            const QByteArray countBytes = mFile.read(8);
            if (countBytes.size() != 8) return false;
            const quint64 count = qFromLittleEndian<quint64>(countBytes.constData());
            if (count > 16 || pos + 24 + count * 8 > mSize) return false;
            const QByteArray raw = mFile.read(qint64(count * 8));
            if (raw.size() != qsizetype(count * 8)) return false;
            for (quint64 i = 0; i < count; i++)
                if (!checkDescription(qFromLittleEndian<quint64>(raw.constData() + i * 8), true)) return false;
        }
        mTextOk.insert(pos);
        return true;
    }

    bool readBlock(quint64 pos, const char *id, QVector<quint64> &links)
    {
        if (++mBlocks > kMaxBlocks) return false;
        if (pos < 64 || mSize < 24 || pos > mSize - 24 || !mFile.seek(qint64(pos))) return false;
        const QByteArray header = mFile.read(24);
        if (header.size() != 24 || !header.startsWith(id)) return false;
        const quint64 length = qFromLittleEndian<quint64>(header.constData() + 8);
        const quint64 count = qFromLittleEndian<quint64>(header.constData() + 16);
        //the blocks walked here carry a handful of links, anything huge is a damaged header
        if (count > 65536 || length < 24 + count * 8 || pos + 24 + count * 8 > mSize) return false;
        const QByteArray raw = mFile.read(qint64(count * 8));
        if (raw.size() != qsizetype(count * 8)) return false;
        links.resize(qsizetype(count));
        for (qsizetype i = 0; i < links.size(); i++)
            links[i] = qFromLittleEndian<quint64>(raw.constData() + i * 8);
        mDataPos = pos + 24 + count * 8;

        //everything but the data lists and the data links points at more description (names,
        //comments, sources, conversions), which mdflib reads before any data
        const bool dataList = qstrcmp(id, "##DL") == 0 || qstrcmp(id, "##HL") == 0 || qstrcmp(id, "##LD") == 0;
        const int dataLink = qstrcmp(id, "##DG") == 0 ? 2 : qstrcmp(id, "##CN") == 0 ? 5 : qstrcmp(id, "##SR") == 0 ? 1 : -1;
        if (!dataList)
        {
            mMetadataEnd = qMax(mMetadataEnd, pos + length);
            for (qsizetype i = 0; i < links.size(); i++)
            {
                if (i == dataLink) continue;
                mMetadataEnd = qMax(mMetadataEnd, links[i]);
                if (!checkDescription(links[i])) return false;
            }
        }
        return true;
    }

    //a linked list whose first link is "next", like DG, CG, CN, FH, AT, EV, SR, DL and LD blocks
    template <typename OnBlock>
    bool walkList(quint64 pos, const char *id, OnBlock onBlock)
    {
        while (pos != 0)
        {
            if (mSeen.contains(pos)) return false;
            mSeen.insert(pos);
            QVector<quint64> links;
            if (!readBlock(pos, id, links) || links.isEmpty()) return false;
            mCurrent = pos;
            if (!onBlock(links)) return false;
            pos = links[0];
        }
        return true;
    }

    /* CN lists, the structure (CN list) or array (CA chain) each channel may own, and conversions.
     * mdflib takes the type of a composition from its first block and then follows link 0 of every
     * block in the chain as that type. */
    bool walkChannels(quint64 pos, int depth)
    {
        if (depth > kMaxDepth) return false;
        return walkList(pos, "##CN", [this, depth](const QVector<quint64> &cn) {
            if (cn.size() < 6) return false;
            if (cn[1] != 0)
            {
                const QByteArray child = peekId(cn[1]);
                if (child == "##CN") { if (!walkChannels(cn[1], depth + 1)) return false; }
                else if (child == "##CA") { if (!walkArrays(cn[1])) return false; }
                else return false;
            }
            if (cn[4] != 0 && !walkConversion(cn[4], 0)) return false;
            return walkData(cn[5], true);
        });
    }

    //conversions nest through their inverse (always read as a conversion) and reference links
    bool walkConversion(quint64 pos, int depth)
    {
        if (mConversionsOk.contains(pos)) return true;
        if (depth > kMaxDepth || mConversionPath.contains(pos)) return false;
        mConversionPath.insert(pos);
        QVector<quint64> cc;
        bool ok = readBlock(pos, "##CC", cc);
        for (qsizetype i = 3; ok && i < cc.size(); i++)
        {
            if (cc[i] == 0) continue;
            if (peekId(cc[i]) == "##CC") ok = walkConversion(cc[i], depth + 1);
            else if (i == 3) ok = false;
        }
        mConversionPath.remove(pos);
        if (ok) mConversionsOk.insert(pos);
        return ok;
    }

    //data links lead to a single block, a header list, or a chain of data lists. collect says whether
    //compressed blocks found here are ones the loader will read (sample reductions are not).
    bool walkData(quint64 pos, bool collect, int depth = 0)
    {
        if (pos == 0) return true;
        if (depth > kMaxDepth) return false;
        const QByteArray id = peekId(pos);
        auto children = [this, collect](const QVector<quint64> &list) {
            //a block past the end of a truncated file is left for mdflib to stop at
            for (qsizetype i = 1; i < list.size(); i++)
                if (list[i] != 0 && peekId(list[i]) == "##DZ") addCompressed(list[i], collect);
            return true;
        };
        if (id == "##HL")
        {
            if (mSeen.contains(pos)) return false;
            mSeen.insert(pos);
            QVector<quint64> hl;
            if (!readBlock(pos, "##HL", hl) || hl.isEmpty()) return false;
            return walkData(hl[0], collect, depth + 1);
        }
        if (id == "##DL") return walkList(pos, "##DL", children);
        if (id == "##LD") return walkList(pos, "##LD", children);
        if (id == "##SR")
            return walkList(pos, "##SR", [this, depth](const QVector<quint64> &sr) {
                return sr.size() < 2 || walkData(sr[1], false, depth + 1);
            });
        if (id == "##DZ") addCompressed(pos, collect);
        return !id.isEmpty();
    }

    void addCompressed(quint64 pos, bool collect)
    {
        if (!collect || mCompressedSeen.contains(pos)) return;
        mCompressedSeen.insert(pos);
        mCompressed.append({ pos, mDataGroup });
    }

    //an array chain may be shared by several channels, so it gets its own loop check
    bool walkArrays(quint64 pos)
    {
        const quint64 head = pos;
        if (mArraysOk.contains(head)) return true;
        QSet<quint64> chain;
        while (pos != 0)
        {
            if (chain.contains(pos)) return false;
            chain.insert(pos);
            QVector<quint64> ca;
            if (!readBlock(pos, "##CA", ca) || ca.isEmpty()) return false;
            pos = ca[0];
        }
        mArraysOk.insert(head);
        return true;
    }

    bool walkHierarchy(quint64 pos, int depth)
    {
        if (depth > kMaxDepth) return false;
        return walkList(pos, "##CH", [this, depth](const QVector<quint64> &ch) {
            return ch.size() < 2 || walkHierarchy(ch[1], depth + 1);
        });
    }
};

//reads link number index of the block at pos, 0 if there is no such link
quint64 readMdf4Link(QFile &file, quint64 pos, int index)
{
    if (!file.seek(qint64(pos))) return 0;
    const QByteArray header = file.read(24);
    if (header.size() != 24) return 0;
    if (qFromLittleEndian<quint64>(header.constData() + 16) <= quint64(index)) return 0;
    if (!file.seek(qint64(pos + 24 + quint64(index) * 8))) return 0;
    const QByteArray link = file.read(8);
    return (link.size() == 8) ? qFromLittleEndian<quint64>(link.constData()) : 0;
}

/* mdflib inflates a compressed (DZ) block without checking whether that worked. A block cut off by
 * the end of the file, or a damaged one, then turns into records full of leftover bytes, which
 * come out as made up frames. So inflate every one of them up front to see. The good beginning of
 * the first bad block gets served to mdflib as a plain block in its place and the file ends there,
 * so everything up to the damage loads just like a cut off uncompressed log. */
struct Mdf4Splice
{
    quint64 pos = 0;      //where the cut off block starts, 0 when nothing needs replacing
    QByteArray block;     //what to serve from there on
};

bool checkCompressedBlocks(QFile &file, const QVector<Mdf4LinkChecker::CompressedBlock> &blocks,
                           quint64 metadataEnd, QSet<quint64> &damagedGroups, Mdf4Splice &splice)
{
    const quint64 fileSize = quint64(file.size());
    constexpr qint64 kChunk = 65536;
    constexpr quint64 kMaxKept = 256ULL * 1024 * 1024;

    struct Bad { quint64 pos; quint64 dataGroup; QByteArray type; QByteArray good; bool cutOff; };
    QVector<Bad> bad;
    for (const auto &block : blocks)
    {
        //DZ header: id, reserved, length, link count, then original block type (2 chars), zip type,
        //reserved, zip parameter, original (inflated) length and compressed length
        QByteArray header;
        if (block.pos + 48 <= fileSize && file.seek(qint64(block.pos))) header = file.read(48);
        const bool headerComplete = header.size() == 48;
        const QByteArray originalType = headerComplete ? header.mid(24, 2) : QByteArray("DT");
        const int zipType = headerComplete ? quint8(header[26]) : -1;
        const quint64 originalLength = headerComplete ? qFromLittleEndian<quint64>(header.constData() + 32) : 0;
        const quint64 compressedLength = headerComplete ? qFromLittleEndian<quint64>(header.constData() + 40) : 0;
        const bool cutOff = !headerComplete || compressedLength > fileSize - (block.pos + 48);

        //a cut off stream inflates exactly up to the cut, but a damaged one may produce wrong bytes for
        //a while before zlib notices, so only a cut off block is worth keeping, and only plain
        //deflate data has a usable beginning (transposed data is useless without its end)
        bool keep = cutOff && zipType == 0;
        QByteArray good;
        bool streamEnd = false, broken = false;
        quint64 produced = 0;
        if (headerComplete)
        {
            z_stream zs{};
            if (inflateInit(&zs) != Z_OK) return false;
            QByteArray in, out(int(kChunk), 0);
            quint64 left = qMin(compressedLength, fileSize - (block.pos + 48));
            file.seek(qint64(block.pos + 48));
            while (!streamEnd && !broken && left > 0)
            {
                in = file.read(qMin<qint64>(kChunk, qint64(left)));
                if (in.isEmpty()) break;
                left -= quint64(in.size());
                zs.next_in = reinterpret_cast<Bytef *>(in.data());
                zs.avail_in = uInt(in.size());
                while (zs.avail_in > 0 && !streamEnd && !broken)
                {
                    zs.next_out = reinterpret_cast<Bytef *>(out.data());
                    zs.avail_out = uInt(out.size());
                    const int ret = inflate(&zs, Z_NO_FLUSH);
                    const quint64 got = quint64(out.size()) - zs.avail_out;
                    produced += got;
                    if (keep)
                    {
                        //stop at the cap rather than skip a chunk, what is kept has to stay a prefix
                        const quint64 room = kMaxKept - quint64(good.size());
                        good.append(out.constData(), qsizetype(qMin(got, room)));
                        if (got > room) keep = false;
                    }
                    if (produced > originalLength) broken = true;   //more than it claims to hold
                    else if (ret == Z_STREAM_END) streamEnd = true;
                    else if (ret != Z_OK && ret != Z_BUF_ERROR) broken = true;
                    else if (ret == Z_BUF_ERROR && got == 0) break;
                }
            }
            inflateEnd(&zs);
        }
        if (!cutOff && streamEnd && !broken && produced == originalLength) continue;

        if (quint64(good.size()) > originalLength) good.truncate(qsizetype(originalLength));
        bad.append({ block.pos, block.dataGroup, originalType, good, cutOff });
    }
    if (bad.isEmpty()) return true;

    /* Serve the file up to the first bad block, then whatever of that block is good as a plain block,
     * then nothing. mdflib reads the records up to there and stops at the end, like it does for any
     * cut off log. That needs every block describing the file to come before the cut, which is how
     * loggers, mdflib and SavvyCAN lay files out. Otherwise skip the data groups the bad blocks
     * belong to. */
    const auto first = std::min_element(bad.cbegin(), bad.cend(), [](const Bad &a, const Bad &b) { return a.pos < b.pos; });
    if (first->pos >= metadataEnd)
    {
        QByteArray replacement(24, 0);
        replacement[0] = '#';
        replacement[1] = '#';
        replacement[2] = first->type.size() == 2 ? first->type[0] : 'D';
        replacement[3] = first->type.size() == 2 ? first->type[1] : 'T';
        qToLittleEndian<quint64>(quint64(24 + first->good.size()), replacement.data() + 8);
        splice.pos = first->pos;
        splice.block = replacement + first->good;
        qWarning() << (first->cutOff ? "MDF4: the file ends in the middle of a compressed block, the log is truncated"
                                     : "MDF4: a compressed block is damaged, only the frames stored before it are loaded");
        return true;
    }
    for (const Bad &b : bad) damagedGroups.insert(b.dataGroup);
    return true;
}

/* Serves the file as it is, except that from Mdf4Splice::pos on it serves the replacement block.
 * Unbuffered, mdflib only ever asks for whole blocks or single bytes. */
class Mdf4SplicedBuffer : public std::streambuf
{
public:
    Mdf4SplicedBuffer(std::shared_ptr<std::filebuf> file, const Mdf4Splice &splice)
        : mFile(std::move(file)), mSplice(off_type(splice.pos)), mTail(splice.block) {}

protected:
    pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode) override
    {
        off_type base = mPos;
        if (dir == std::ios_base::beg) base = 0;
        else if (dir == std::ios_base::end) base = mSplice + mTail.size();
        if (base + off < 0) return pos_type(off_type(-1));
        mPos = base + off;
        return pos_type(mPos);
    }

    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override
    {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }

    std::streamsize xsgetn(char *s, std::streamsize n) override
    {
        std::streamsize done = 0;
        if (mPos < mSplice && n > 0)
        {
            const std::streamsize want = std::streamsize(qMin<off_type>(n, mSplice - mPos));
            if (mFile->pubseekpos(pos_type(mPos), std::ios_base::in) != pos_type(mPos)) return 0;
            const std::streamsize got = mFile->sgetn(s, want);
            done += got;
            mPos += got;
            if (got < want) return done;
        }
        if (done < n && mPos >= mSplice && mPos < mSplice + mTail.size())
        {
            const std::streamsize want = std::streamsize(qMin<off_type>(n - done, mSplice + mTail.size() - mPos));
            memcpy(s + done, mTail.constData() + (mPos - mSplice), size_t(want));
            done += want;
            mPos += want;
        }
        return done;
    }

    int_type underflow() override
    {
        char c;
        const off_type at = mPos;
        if (xsgetn(&c, 1) != 1) return traits_type::eof();
        mPos = at;
        return traits_type::to_int_type(c);
    }

    int_type uflow() override
    {
        char c;
        return xsgetn(&c, 1) == 1 ? traits_type::to_int_type(c) : traits_type::eof();
    }

private:
    std::shared_ptr<std::filebuf> mFile;
    off_type mSplice;
    QByteArray mTail;
    off_type mPos = 0;
};

/* mdflib writes the records from a thread of its own, and a failed write there (disk full, a pulled
 * USB stick, a dropped network share) escapes as an exception that ends the whole program. So tell
 * mdflib every write worked, remember that one did not, and fail the save once mdflib is done.
 * Reads after a failure get zeros for the same reason. */
class Mdf4WriteGuard : public std::streambuf
{
public:
    explicit Mdf4WriteGuard(std::shared_ptr<std::filebuf> file) : mFile(std::move(file)) {}
    bool failed() const { return mFailed; }

protected:
    std::streamsize xsputn(const char *s, std::streamsize n) override
    {
        if (!mFailed && mFile->sputn(s, n) != n) mFailed = true;
        return n;
    }

    int_type overflow(int_type c) override
    {
        if (!traits_type::eq_int_type(c, traits_type::eof()) && !mFailed
            && traits_type::eq_int_type(mFile->sputc(traits_type::to_char_type(c)), traits_type::eof()))
            mFailed = true;
        return traits_type::not_eof(c);
    }

    std::streamsize xsgetn(char *s, std::streamsize n) override
    {
        if (!mFailed) return mFile->sgetn(s, n);
        memset(s, 0, size_t(n));
        return n;
    }

    int_type underflow() override { return mFailed ? traits_type::to_int_type(0) : mFile->sgetc(); }
    int_type uflow() override { return mFailed ? traits_type::to_int_type(0) : mFile->sbumpc(); }

    pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode which) override
    {
        return mFile->pubseekoff(off, dir, which);
    }

    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override
    {
        return mFile->pubseekpos(pos, which);
    }

    int sync() override
    {
        if (mFile->pubsync() != 0) mFailed = true;
        return 0;
    }

private:
    std::shared_ptr<std::filebuf> mFile;
    std::atomic<bool> mFailed{false};
};

//exact name lookup - mdflib's GetChannel() matches substrings, so asking it for
//"CAN_DataFrame.ID" also finds "CAN_DataFrame.IDE" in a file that lists that one first
const mdf::IChannel *findChannel(const mdf::IChannelGroup &cg, const std::string &name)
{
    for (const auto *cn : cg.Channels())
        if (cn != nullptr && cn->Name() == name) return cn;
    return nullptr;
}

bool isVirtual(const mdf::IChannel &cn)
{
    return cn.Type() == mdf::ChannelType::VirtualData || cn.Type() == mdf::ChannelType::VirtualMaster;
}

//A virtual channel stores nothing, its value is its conversion applied to the sample index.
//Without a conversion all it can tell us is the sample index, which is useless here.
const mdf::IChannel *usable(const mdf::IChannel *cn)
{
    if (cn != nullptr && isVirtual(*cn) && cn->ChannelConversion() == nullptr) return nullptr;
    return cn;
}

//CANedge (and others) name their groups CAN<bus>_Rx / _Tx / _IDE and may leave the matching
//channel virtual. Used only when the channel itself is missing.
struct Mdf4GroupNameHints
{
    int bus = -1;          //0 based, -1 when the name does not say
    bool tx = false;
    bool extended = false;

    explicit Mdf4GroupNameHints(const std::string &name)
    {
        extended = name.find("_IDE") != std::string::npos;
        tx = name.find("_Tx") != std::string::npos;
        const auto can = name.find("CAN");
        if (can == std::string::npos) return;
        size_t end = can + 3;
        while (end < name.size() && std::isdigit(static_cast<unsigned char>(name[end]))) end++;
        if (end > can + 3 && end - (can + 3) <= 3)
        {
            const int value = std::stoi(name.substr(can + 3, end - (can + 3)));
            if (value >= 1) bus = value - 1;
        }
    }
};

//Collects frames from every CAN group in the file
struct Mdf4FrameSink
{
    QVector<CANFrame> *frames = nullptr;
    qint64 startNs = 0;
    std::vector<qsizetype> busFromChannel;  //frames whose bus came straight from a BusChannel value
    bool sawBusZero = false;
    quint64 dropped = 0;
    int pump = 0;

    void add(const CANFrame &frame, bool rawBus)
    {
        if (rawBus)
        {
            busFromChannel.push_back(frames->size());
            if (frame.bus == 0) sawBusZero = true;
        }
        frames->append(frame);
        //big logs take a while, keep the progress dialog alive like the other loaders do
        if (++pump >= 20000) { pump = 0; qApp->processEvents(); }
    }
};

/* One ASAM bus logging channel group (CAN_DataFrame, CAN_RemoteFrame or CAN_ErrorFrame), turned
 * into CANFrames record by record as mdflib reads the data. Nothing is buffered per sample, so the
 * cycle count a file claims (which may be garbage) never decides how much memory gets allocated. */
class Mdf4CanGroupReader : public mdf::ISampleObserver
{
public:
    enum Kind { DataFrame, RemoteFrame, ErrorFrame };

    //vlsdGroup is the record id of the channel group holding the payloads, when the caller found one
    //mdflib cannot report (it takes record id 0 to mean "no such group")
    Mdf4CanGroupReader(const mdf::IDataGroup &dg, const mdf::IChannelGroup &cg, Kind kind,
                       const mdf::IChannelObserver *remoteTime, Mdf4FrameSink &sink, qint64 vlsdGroup = -1)
        : mdf::ISampleObserver(dg), mGroup(cg), mKind(kind), mHints(cg.Name()),
          mRemoteTime(remoteTime), mSink(sink)
    {
        const std::string prefix = (kind == DataFrame) ? "CAN_DataFrame." : (kind == RemoteFrame) ? "CAN_RemoteFrame." : "CAN_ErrorFrame.";
        auto channel = [&](const char *member) { return usable(findChannel(cg, prefix + member)); };
        mTime = usable(cg.GetMasterChannel());
        mBus = channel("BusChannel");
        mId = channel("ID");
        mIde = channel("IDE");
        mDlc = channel("DLC");
        mLength = channel("DataLength");
        mData = channel("DataBytes");
        mDir = channel("Dir");
        mEdl = channel("EDL");
        mBrs = channel("BRS");
        mEsi = channel("ESI");
        mErrorType = channel("ErrorType");

        //only listen to this group's records (and its VLSD data records, if the payload lives there)
        mRecordId = cg.RecordId();
        record_id_list_.clear();
        record_id_list_.insert(mRecordId);
        if (mData != nullptr && mData->Type() == mdf::ChannelType::VariableLength && (mData->VlsdRecordId() > 0 || vlsdGroup >= 0))
        {
            mHasVlsd = true;
            mVlsdRecordId = (vlsdGroup >= 0) ? uint64_t(vlsdGroup) : mData->VlsdRecordId();
            record_id_list_.insert(mVlsdRecordId);
        }
    }

    bool OnSample(uint64_t sample, uint64_t record_id, const std::vector<uint8_t> &record) override
    {
        /* With VLSD storage the payload arrives as a record of its own. Pair it with the frame record
         * by sample number, whichever of the two turns up first. */
        if (record_id == mRecordId)
        {
            if (!mHasVlsd) emitFrame(sample, record, nullptr);
            else if (auto it = mPendingData.find(sample); it != mPendingData.end())
            {
                emitFrame(sample, record, &it->second);
                mPendingData.erase(it);
            }
            else mPendingRecords.emplace(sample, record);
        }
        else if (mHasVlsd && record_id == mVlsdRecordId)
        {
            if (auto it = mPendingRecords.find(sample); it != mPendingRecords.end())
            {
                emitFrame(sample, it->second, &record);
                mPendingRecords.erase(it);
            }
            else mPendingData.emplace(sample, record);
        }
        return true;
    }

    //frames whose payload never arrived (a truncated log) cannot be rebuilt
    quint64 finish()
    {
        const quint64 incomplete = mPendingRecords.size();
        mPendingRecords.clear();
        mPendingData.clear();
        return incomplete;
    }

    quint64 emitted() const { return mEmitted; }
    const mdf::IChannelGroup &group() const { return mGroup; }

private:
    const mdf::IChannelGroup &mGroup;
    Kind mKind;
    Mdf4GroupNameHints mHints;
    const mdf::IChannelObserver *mRemoteTime;
    Mdf4FrameSink &mSink;
    const mdf::IChannel *mTime = nullptr, *mBus = nullptr, *mId = nullptr, *mIde = nullptr, *mDlc = nullptr,
                        *mLength = nullptr, *mData = nullptr, *mDir = nullptr, *mEdl = nullptr, *mBrs = nullptr,
                        *mEsi = nullptr, *mErrorType = nullptr;
    uint64_t mRecordId = 0, mVlsdRecordId = 0;
    bool mHasVlsd = false;
    std::unordered_map<uint64_t, std::vector<uint8_t>> mPendingRecords, mPendingData;
    quint64 mEmitted = 0;

    //Raw value for IDs, flags and codes. A virtual channel only exists through its conversion.
    bool readRaw(const mdf::IChannel *cn, uint64_t sample, const std::vector<uint8_t> &record, uint64_t &value) const
    {
        if (cn == nullptr) return false;
        if (isVirtual(*cn))
        {
            double eng = 0.0;
            if (!GetEngValue(*cn, sample, record, eng) || !std::isfinite(eng) || eng < 0.0) return false;
            value = static_cast<uint64_t>(std::llround(eng));
            return true;
        }
        return GetChannelValue(*cn, sample, record, value);
    }

    //Numbers that may be scaled or looked up, like CANedge's DataLength which stores the FD DLC
    //code and turns it into a byte count through a value to value table
    bool readNumber(const mdf::IChannel *cn, uint64_t sample, const std::vector<uint8_t> &record, double &value) const
    {
        if (cn == nullptr) return false;
        const auto *cc = cn->ChannelConversion();
        bool numeric = false;
        if (cc != nullptr)
        {
            switch (cc->Type())
            {
            case mdf::ConversionType::Linear:
            case mdf::ConversionType::Rational:
            case mdf::ConversionType::ValueToValueInterpolation:
            case mdf::ConversionType::ValueToValue:
            case mdf::ConversionType::ValueRangeToValue:
                numeric = true;
                break;
            default:
                break;
            }
        }
        if (numeric || isVirtual(*cn)) return GetEngValue(*cn, sample, record, value) && std::isfinite(value);
        uint64_t raw = 0;
        if (!GetChannelValue(*cn, sample, record, raw)) return false;
        value = static_cast<double>(raw);
        return true;
    }

    void emitFrame(uint64_t sample, const std::vector<uint8_t> &record, const std::vector<uint8_t> *vlsd)
    {
        static const int kFdLengths[] = { 12, 16, 20, 24, 32, 48, 64 };
        CANFrame frame;
        uint64_t value = 0;
        double number = 0.0;

        uint64_t rawId = 0;
        const bool haveId = readRaw(mId, sample, record, rawId);
        if (mKind != ErrorFrame && !haveId) { mSink.dropped++; return; }

        //bus: BusChannel as stored (1 or 0 based, settled once the whole file is read), else the group name
        bool rawBus = false;
        if (readNumber(mBus, sample, record, number) && number >= 0.0 && number < 256.0)
        {
            frame.bus = static_cast<int>(std::llround(number));
            rawBus = true;
        }
        else frame.bus = qMax(mHints.bus, 0);

        if (readRaw(mDir, sample, record, value)) frame.isReceived = (value == 0);
        else frame.isReceived = !mHints.tx;

        if (mKind == ErrorFrame)
        {
            QCanBusFrame::FrameErrors errors = QCanBusFrame::UnknownError;
            if (readRaw(mErrorType, sample, record, value))
            {
                switch (value)
                {
                case 1: case 2: case 3: case 4: errors = QCanBusFrame::ProtocolViolationError; break; //bit, form, stuffing, CRC
                case 5: errors = QCanBusFrame::MissingAcknowledgmentError; break;
                default: break;
                }
            }
            frame.setFrameType(QCanBusFrame::ErrorFrame);
            frame.setError(errors);
            std::vector<uint8_t> data;
            if (vlsd) data = *vlsd;
            if (mData != nullptr && (vlsd || GetChannelValue(*mData, sample, record, data)))
            {
                if (readNumber(mLength, sample, record, number) && number >= 0.0 && number < double(data.size()))
                    data.resize(size_t(number));
                if (data.size() > 8) data.resize(8);
                frame.setPayload(QByteArray(reinterpret_cast<const char *>(data.data()), int(data.size())));
            }
        }
        else
        {
            //extended: the IDE channel, else the group name, else bit 31 of the ID. An ID that does not
            //fit in 11 bits is extended whatever the file says, as in every other loader.
            bool extended = false;
            if (readRaw(mIde, sample, record, value)) extended = (value != 0);
            else extended = mHints.extended || (rawId & 0x80000000ULL) != 0;
            const quint32 id = static_cast<quint32>(rawId & 0x1FFFFFFFULL);
            if (id > 0x7FF) extended = true;
            frame.setFrameId(id);
            frame.setExtendedFrameFormat(extended);

            uint64_t dlc = 0;
            const bool haveDlc = readRaw(mDlc, sample, record, dlc);
            bool edl = false, brs = false, esi = false;
            if (readRaw(mEdl, sample, record, value)) edl = (value != 0);
            if (readRaw(mBrs, sample, record, value)) brs = (value != 0);
            if (readRaw(mEsi, sample, record, value)) esi = (value != 0);

            if (mKind == RemoteFrame)
            {
                //remote frames carry no data, only the length they ask for in the DLC (classic CAN, so at
                //most 8). Some writers leave DataLength at 0 for them, so it is only a fallback.
                int length = 0;
                if (haveDlc) length = int(qMin<uint64_t>(dlc, 8));
                else if (readNumber(mLength, sample, record, number) && number >= 0.0) length = int(qMin(number, 8.0));
                frame.setFrameType(QCanBusFrame::RemoteRequestFrame);
                frame.setPayload(QByteArray(length, 0));
            }
            else
            {
                //a group without a DataBytes channel only ever logged empty frames. A VLSD record is the
                //payload itself (mdflib would look for an invalidation bit inside it).
                std::vector<uint8_t> data;
                if (vlsd) data = *vlsd;
                else if (mData != nullptr && !GetChannelValue(*mData, sample, record, data))
                {
                    mSink.dropped++;
                    return;
                }

                size_t length = data.size();
                if (readNumber(mLength, sample, record, number) && number >= 0.0) length = size_t(number);
                else if (haveDlc) length = (dlc <= 8) ? size_t(dlc) : ((edl || data.size() > 8) ? size_t(kFdLengths[qMin<uint64_t>(dlc, 15) - 9]) : 8);
                if (length < data.size()) data.resize(length);
                if (data.size() > 64) data.resize(64);

                frame.setFrameType(QCanBusFrame::DataFrame);
                frame.setPayload(QByteArray(reinterpret_cast<const char *>(data.data()), int(data.size())));
                const bool fd = edl || data.size() > 8;
                frame.setFlexibleDataRateFormat(fd);
                frame.setBitrateSwitch(fd && brs);
                frame.setErrorStateIndicator(fd && esi);
            }
        }

        //time: the group's own master, or the master of the group this one borrows it from (MDF 4.2
        //remote master), plus the measurement start. Integer nanoseconds so nothing gets rounded twice.
        double relative = 0.0;
        bool haveTime = false;
        if (mTime != nullptr) haveTime = GetEngValue(*mTime, sample, record, relative);
        else if (mRemoteTime != nullptr && sample < mRemoteTime->NofSamples()) haveTime = mRemoteTime->GetEngValue(sample, relative);
        //relative times may legally be negative, but must stay inside what qint64 nanoseconds can hold
        if (!haveTime || !std::isfinite(relative) || std::fabs(relative) > 9.0e9) relative = 0.0;
        const qint64 absNs = mSink.startNs + std::llround(relative * 1.0e9);
        const qint64 us = (absNs >= 0) ? (absNs + 500) / 1000 : -((-absNs + 500) / 1000);
        frame.setTimeStamp(QCanBusFrame::TimeStamp(0, us));

        mEmitted++;
        mSink.add(frame, rawBus);
    }
};

//measurement start in ns since 1970 UTC
qint64 mdf4StartNs(const mdf::IHeader *header)
{
    if (header == nullptr) return 0;
    qint64 startNs = static_cast<qint64>(header->StartTime());
    /* With the "local time" flag set the start is the writer's wall clock rather than UTC
     * (python-can writes files like this). The file does not say which zone that was, so the best
     * guess is the zone of the machine reading it. */
    const auto *stamp = header->StartTimestamp();
    if (stamp != nullptr && stamp->GetTimeType() == mdf::timetype::kLocalTime)
    {
        const qint64 ms = startNs / 1000000;
        const qint64 sub = startNs % 1000000;
        const QDateTime wall = QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC);
        startNs = QDateTime(wall.date(), wall.time(), QTimeZone::LocalTime).toMSecsSinceEpoch() * 1000000LL + sub;
    }
    return startNs;
}

bool loadMDF4Frames(const QString &filename, QVector<CANFrame> *frames)
{
    using namespace mdf;

    QFile raw(filename);
    if (!raw.open(QIODevice::ReadOnly)) return false;
    Mdf4LinkChecker links(raw);
    if (!links.check())
    {
        qWarning() << "MDF4: block structure of" << filename << "is damaged, not loading it";
        return false;
    }
    const quint64 fileSize = quint64(raw.size());
    raw.seek(0);
    const bool unfinalized = raw.read(8) == "UnFinMF ";

    //what kind of bus logging group, if any, a channel group is
    auto kindOf = [](const IChannelGroup &cg, Mdf4CanGroupReader::Kind &kind) {
        if (findChannel(cg, "CAN_DataFrame.ID")) { kind = Mdf4CanGroupReader::DataFrame; return true; }
        if (findChannel(cg, "CAN_RemoteFrame.ID")) { kind = Mdf4CanGroupReader::RemoteFrame; return true; }
        for (const auto *cn : cg.Channels())
            if (cn != nullptr && cn->Name().rfind("CAN_ErrorFrame.", 0) == 0) { kind = Mdf4CanGroupReader::ErrorFrame; return true; }
        return false;
    };
    auto findGroup = [](const DataGroupList &groups, quint64 pos, IDataGroup **dataGroup) -> IChannelGroup * {
        for (auto *dg : groups)
            if (dg != nullptr)
                for (auto *cg : dg->ChannelGroups())
                    if (cg != nullptr && quint64(cg->Index()) == pos) { if (dataGroup) *dataGroup = dg; return cg; }
        return nullptr;
    };

    auto file = std::make_shared<std::filebuf>();
    if (!file->open(mdfNativePath(filename), std::ios::in | std::ios::binary)) return false;
    auto reader = std::make_unique<MdfReader>(std::static_pointer_cast<std::streambuf>(file));
    if (!reader->IsOk() || !reader->ReadEverythingButData() || reader->GetFile() == nullptr) return false;

    DataGroupList dataGroups;
    reader->GetFile()->DataGroups(dataGroups);

    /* Only the data groups that hold CAN frames (and the ones they borrow their time from) get read,
     * so only their compressed blocks have to be good. Damage elsewhere must not cost any frames. */
    QSet<quint64> wanted;
    for (auto *dg : dataGroups)
    {
        if (dg == nullptr) continue;
        for (auto *cg : dg->ChannelGroups())
        {
            Mdf4CanGroupReader::Kind kind;
            if (cg == nullptr || !kindOf(*cg, kind)) continue;
            wanted.insert(quint64(dg->Index()));
            IDataGroup *masterDg = nullptr;
            if (cg->GetMasterChannel() == nullptr && (cg->Flags() & CgFlag::RemoteMaster) != 0
                && findGroup(dataGroups, readMdf4Link(raw, quint64(cg->Index()), 6), &masterDg) != nullptr)
                wanted.insert(quint64(masterDg->Index()));
        }
    }
    QVector<Mdf4LinkChecker::CompressedBlock> toCheck;
    for (const auto &block : links.compressedBlocks())
        if (wanted.contains(block.dataGroup)) toCheck.append(block);
    QSet<quint64> damagedGroups;
    Mdf4Splice splice;
    if (!checkCompressedBlocks(raw, toCheck, links.metadataEnd(), damagedGroups, splice)) return false;

    if (splice.pos != 0)
    {
        //same description, data served only up to the damage
        dataGroups.clear();
        reader.reset();
        reader = std::make_unique<MdfReader>(std::static_pointer_cast<std::streambuf>(std::make_shared<Mdf4SplicedBuffer>(file, splice)));
        if (!reader->IsOk() || !reader->ReadEverythingButData() || reader->GetFile() == nullptr) return false;
        reader->GetFile()->DataGroups(dataGroups);
    }
    const MdfFile *mdfFile = reader->GetFile();

    Mdf4FrameSink sink;
    sink.frames = frames;
    sink.startNs = mdf4StartNs(mdfFile->Header());

    /* MDF 4.2 lets a group borrow its time channel from another group (asammdf writes 4.20 files
     * this way, the time sits in a group of its own in the previous data group). mdflib does not
     * follow that link, so read those time channels up front. */
    std::map<const IChannelGroup *, std::unique_ptr<IChannelObserver>> remoteTimes;
    std::set<const IChannelGroup *> noTime;
    {
        std::set<IDataGroup *> masterGroupsToRead;
        for (auto *dg : dataGroups)
        {
            if (dg == nullptr) continue;
            for (auto *cg : dg->ChannelGroups())
            {
                Mdf4CanGroupReader::Kind kind;
                if (cg == nullptr || !kindOf(*cg, kind) || cg->GetMasterChannel() != nullptr) continue;
                if ((cg->Flags() & CgFlag::RemoteMaster) == 0) continue;
                IDataGroup *masterDg = nullptr;
                IChannelGroup *masterCg = findGroup(dataGroups, readMdf4Link(raw, quint64(cg->Index()), 6), &masterDg);
                if (masterCg == nullptr) continue;
                if (damagedGroups.contains(quint64(masterDg->Index())))
                {
                    //its times are gone, and frames without them are no use
                    noTime.insert(cg);
                    continue;
                }
                const IChannel *masterCn = masterCg->GetMasterChannel();
                //an observer holds every sample, so do not trust a count the file cannot possibly hold
                if (masterCn == nullptr || masterCg->NofSamples() > fileSize * 64) continue;
                remoteTimes[cg] = CreateChannelObserver(*masterDg, *masterCg, *masterCn);
                masterGroupsToRead.insert(masterDg);
            }
        }
        for (IDataGroup *masterDg : masterGroupsToRead)
            if (!reader->ReadData(*masterDg))
                qWarning() << "MDF4: could not read the time channel data of" << filename;
    }

    quint64 claimed = 0;
    for (auto *dg : dataGroups)
        if (dg != nullptr)
            for (auto *cg : dg->ChannelGroups())
            {
                Mdf4CanGroupReader::Kind kind;
                if (cg != nullptr && kindOf(*cg, kind)) claimed += cg->NofSamples();
            }
    //the count comes from the file and may be nonsense, so it only ever sizes a hint
    frames->reserve(qsizetype(qMin<quint64>(claimed, fileSize / 4 + 1024)));

    for (auto *dg : dataGroups)
    {
        if (dg == nullptr) continue;
        if (damagedGroups.contains(quint64(dg->Index())))
        {
            bool holdsFrames = false;
            for (auto *cg : dg->ChannelGroups())
            {
                Mdf4CanGroupReader::Kind kind;
                if (cg != nullptr && kindOf(*cg, kind)) holdsFrames = true;
            }
            if (holdsFrames) qWarning() << "MDF4: a compressed block in" << filename << "is damaged, skipping the frames stored with it";
            continue;
        }
        std::vector<std::unique_ptr<Mdf4CanGroupReader>> readers;
        for (auto *cg : dg->ChannelGroups())
        {
            Mdf4CanGroupReader::Kind kind;
            if (cg == nullptr || !kindOf(*cg, kind)) continue;
            if (noTime.count(cg))
            {
                qWarning() << "MDF4: the time channel of" << QString::fromStdString(cg->Name()) << "is damaged, skipping its frames";
                continue;
            }
            /* mdflib takes a VLSD record id of 0 to mean the payload sits in a signal data block, but 0
             * is a valid record id for the channel group holding the payloads. Look for that group. */
            qint64 vlsdGroup = -1;
            const std::string prefix = (kind == Mdf4CanGroupReader::DataFrame) ? "CAN_DataFrame." : (kind == Mdf4CanGroupReader::RemoteFrame) ? "CAN_RemoteFrame." : "CAN_ErrorFrame.";
            if (const IChannel *data = findChannel(*cg, prefix + "DataBytes");
                data != nullptr && data->Type() == ChannelType::VariableLength && data->VlsdRecordId() == 0)
                if (const IChannelGroup *payloads = findGroup(dataGroups, readMdf4Link(raw, quint64(data->Index()), 5), nullptr);
                    payloads != nullptr && (payloads->Flags() & CgFlag::VlsdChannel) != 0)
                    vlsdGroup = qint64(payloads->RecordId());
            const auto remote = remoteTimes.find(cg);
            readers.push_back(std::make_unique<Mdf4CanGroupReader>(*dg, *cg, kind,
                remote != remoteTimes.end() ? remote->second.get() : nullptr, sink, vlsdGroup));
        }
        if (readers.empty()) continue;

        /* An unfinalized file (a logger still had it open) says how many records it holds only once
         * mdflib has counted them, and mdflib only counts a single data block. */
        if (unfinalized && links.listedGroups().contains(quint64(dg->Index())))
            qWarning() << "MDF4:" << filename << "was never finalized and spreads its data over several blocks, some frames may be missing";

        if (!reader->ReadData(*dg)) qWarning() << "MDF4: part of" << filename << "could not be read, the log may be damaged";

        for (auto &groupReader : readers)
        {
            const quint64 incomplete = groupReader->finish();
            const quint64 total = groupReader->group().NofSamples();
            if (incomplete > 0 || groupReader->emitted() < total)
                qWarning() << "MDF4:" << QString::fromStdString(groupReader->group().Name()) << "-"
                           << groupReader->emitted() << "of" << total << "frames could be read, the log may be truncated";
        }
        readers.clear();
        dg->ClearData();
    }
    if (sink.dropped > 0) qWarning() << "MDF4:" << sink.dropped << "unreadable records skipped in" << filename;

    /* BusChannel is 1 based in the ASAM layout (CANedge, PEAK, SavvyCAN itself), but python-can and
     * friends write their 0 based channel numbers. A 0 anywhere means the file counts from 0. */
    if (!sink.sawBusZero)
        for (qsizetype index : sink.busFromChannel) (*frames)[index].bus -= 1;

    //every group is read on its own, so put the frames back into time order
    if (!std::is_sorted(frames->cbegin(), frames->cend()))
        std::stable_sort(frames->begin(), frames->end());
    return true;
}

} //anonymous namespace

/* Writes an ASAM MDF4 bus logging file (CAN_DataFrame / CAN_RemoteFrame / CAN_ErrorFrame groups).
 * The file is built next to the target and only replaces it once it is complete, so a failed save
 * never costs the user the file that was there before. */
bool FrameFileIO::saveMDF4File(QString filename, const QVector<CANFrame>* frames)
{
    using namespace mdf;
    installMdfLogSink();

    /* The caller usually hands us the live capture buffer and the processEvents() calls below let
     * the capture carry on, which may trim that buffer while we walk it. A shallow copy pins the
     * frames we started with. Writing in time order also gives readers a monotonic time channel. */
    const QVector<CANFrame> snapshot = *frames;
    std::vector<qsizetype> order(size_t(snapshot.size()));
    std::iota(order.begin(), order.end(), qsizetype(0));
    std::stable_sort(order.begin(), order.end(), [&snapshot](qsizetype a, qsizetype b) {
        return frameTimeUs(snapshot.at(a)) < frameTimeUs(snapshot.at(b));
    });

    //MLSD storage reserves the same number of bytes in every record, so size it to the largest payload
    int maxPayload = 8;
    for (const auto &frame : snapshot) maxPayload = qMax(maxPayload, int(frame.payload().size()));
    maxPayload = qMin(maxPayload, 64);

    const QFileInfo target(filename);
    //short, so a target name near the 255 character limit still leaves room for it
    const QString tempName = target.absolutePath() + QLatin1String("/.svc")
                           + QString::number(QRandomGenerator::global()->generate64(), 36) + QLatin1String(".tmp");
    const std::filesystem::path tempPath = mdfNativePath(tempName);
    bool ok = false;
    quint64 skipped = 0;

    try
    {
        auto buffer = std::make_shared<std::filebuf>();
        if (!buffer->open(tempPath, std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc))
        {
            qWarning() << "MDF4 save could not create a file in" << target.absolutePath();
            return false;
        }
        auto guard = std::make_shared<Mdf4WriteGuard>(buffer);

        auto writer = MdfFactory::CreateMdfWriter(MdfWriterType::MdfConverter);
        //the stream version of Init() always starts a new file, the filename one appends to an existing file
        if (writer && writer->Init(std::static_pointer_cast<std::streambuf>(guard)))
        {
            auto *header = writer->Header();
            auto *history = header->CreateFileHistory();
            history->Time(static_cast<uint64_t>(QDateTime::currentDateTimeUtc().toMSecsSinceEpoch()) * 1000000ULL);
            history->Description("CAN bus log converted by SavvyCAN");
            history->ToolName("SavvyCAN");
            history->ToolVersion("2.0");
            history->UserName("");

            writer->BusType(MdfBusType::CAN);
            writer->StorageType(MdfStorageType::MlsdStorage);
            writer->MaxLength(static_cast<size_t>(maxPayload));
            //all groups, so remote and error frames have somewhere to go and python-can 4.2 reads the file
            writer->MandatoryMembersOnly(false);
            writer->CreateBusLogConfiguration();
            writer->PreTrigTime(0.0);
            //compressed is a fraction of the size, and keeps asammdf before 8.7 from dropping records
            //(apart from files of only a few frames, which mdflib leaves uncompressed)
            writer->CompressData(true);

            auto *lastDg = header->LastDataGroup();
            const IChannelGroup *dataGroup = lastDg ? lastDg->GetChannelGroup("CAN_DataFrame") : nullptr;
            const IChannelGroup *remoteGroup = lastDg ? lastDg->GetChannelGroup("CAN_RemoteFrame") : nullptr;
            const IChannelGroup *errorGroup = lastDg ? lastDg->GetChannelGroup("CAN_ErrorFrame") : nullptr;

            bool microsecondMaster = false;
            if (dataGroup != nullptr && remoteGroup != nullptr && errorGroup != nullptr)
            {
                for (const IChannelGroup *cg : { dataGroup, remoteGroup, errorGroup })
                {
                    /* mdflib labels the IDE flag "Standard"/"Extended" with a value to text table. asammdf
                     * then reads the label instead of the flag and loses every 29 bit message when it
                     * decodes the log with a DBC, so store the plain flag. */
                    for (const char *ide : { "CAN_DataFrame.IDE", "CAN_RemoteFrame.IDE", "CAN_ErrorFrame.IDE" })
                        if (auto *cn = findChannel(*cg, ide))
                            if (auto *cc = cn->ChannelConversion()) cc->Type(ConversionType::NoConversion);
                    if (auto *master = cg->GetMasterChannel())
                    {
                        master->Unit("s");  //the values are seconds after conversion
                        microsecondMaster = (master->DataType() == ChannelDataType::UnsignedIntegerLe);
                    }
                }
            }

            if (dataGroup != nullptr && remoteGroup != nullptr && errorGroup != nullptr && writer->InitMeasurement())
            {
                /* Logs that carry real dates keep them. Anything else (relative times, typically starting
                 * at 0) is anchored at the current time, since an MF4 file has to say when it started.
                 * Devices can be set to stamp frames either way, so a few relative frames in a dated log
                 * are put at its start rather than moving the whole log decades ahead. */
                constexpr qint64 kEpochUs = 946684800000000LL;   //2000-01-01
                const qint64 minUs = order.empty() ? 0 : frameTimeUs(snapshot.at(order.front()));
                const qint64 maxUs = order.empty() ? 0 : frameTimeUs(snapshot.at(order.back()));
                const bool epoch = maxUs > kEpochUs;
                qint64 time0Us = qMin<qint64>(0, minUs);
                if (epoch)
                    for (qsizetype index : order)
                        if (frameTimeUs(snapshot.at(index)) > kEpochUs) { time0Us = frameTimeUs(snapshot.at(index)); break; }
                const uint64_t baseNs = epoch ? uint64_t(time0Us) * 1000ULL
                                              : uint64_t(QDateTime::currentDateTimeUtc().toMSecsSinceEpoch()) * 1000000ULL;
                quint64 pinned = 0;
                /* mdflib stores this time channel as whole microseconds and truncates on the way in, so
                 * frames exactly on a microsecond would sometimes land one early. Aim at the middle. */
                const uint64_t biasNs = microsecondMaster ? 500 : 0;

                writer->StartMeasurement(baseNs);

                int pump = 0;
                for (qsizetype index : order)
                {
                    const CANFrame &frame = snapshot.at(index);
                    if (++pump > 500) { qApp->processEvents(); pump = 0; }

                    //BusChannel is one byte and 0 is not a valid bus in the ASAM layout
                    if (frame.bus < 0 || frame.bus > 254) { skipped++; continue; }

                    qint64 relativeUs = frameTimeUs(frame) - time0Us;
                    if (relativeUs < 0) { relativeUs = 0; pinned++; }
                    const uint64_t timeNs = baseNs + uint64_t(relativeUs) * 1000ULL + biasNs;

                    CanMessage msg;
                    msg.BusChannel(static_cast<uint8_t>(frame.bus + 1));
                    msg.Dir(!frame.isReceived);  //ASAM: 0 = Rx, 1 = Tx

                    if (frame.frameType() == QCanBusFrame::ErrorFrame)
                    {
                        const QCanBusFrame::FrameErrors errors = frame.error();
                        msg.ErrorType((errors & QCanBusFrame::MissingAcknowledgmentError) ? CanErrorType::ACK_ERROR : CanErrorType::UNKNOWN_ERROR);
                        writer->SaveCanMessage(*errorGroup, timeNs, msg);
                        continue;
                    }

                    //MessageId() keeps the IDE flag in bit 31 and ExtendedId() sets or clears it
                    msg.MessageId(frame.frameId());
                    msg.ExtendedId(frame.hasExtendedFrameFormat());

                    if (frame.frameType() == QCanBusFrame::RemoteRequestFrame)
                    {
                        //DataBytes() sets DLC and DataLength, a remote frame only asks for that many bytes
                        msg.Rtr(true);
                        msg.DataBytes(std::vector<uint8_t>(size_t(qMin<qsizetype>(frame.payload().size(), 8)), 0x00));
                        writer->SaveCanMessage(*remoteGroup, timeNs, msg);
                    }
                    else
                    {
                        const QByteArray payload = frame.payload().left(64);
                        const bool fd = frame.hasFlexibleDataRateFormat() || payload.size() > 8;
                        msg.DataBytes(std::vector<uint8_t>(payload.cbegin(), payload.cend()));
                        msg.Edl(fd);
                        msg.Brs(fd && frame.hasBitrateSwitch());
                        msg.Esi(fd && frame.hasErrorStateIndicator());
                        writer->SaveCanMessage(*dataGroup, timeNs, msg);
                    }
                }

                writer->StopMeasurement(baseNs + uint64_t(qMax<qint64>(0, maxUs - time0Us)) * 1000ULL + biasNs);
                ok = writer->FinalizeMeasurement();
                if (pinned > 0) qWarning() << "MDF4 save put" << pinned << "frames with relative timestamps at the start of the dated log";
            }
        }
        writer.reset();
        if (guard->failed())
        {
            qWarning() << "MDF4 save could not write" << filename << "(disk full?)";
            ok = false;
        }
        //the writer was given a stream rather than a file name, so closing the file is up to us
        if (buffer->close() == nullptr) ok = false;
    }
    catch (const std::exception &e)
    {
        qWarning() << "MDF4 save failed:" << e.what();
        ok = false;
    }

    std::error_code error;
    if (ok)
    {
        //replaces the target in one step, an existing file is only gone once the new one is in place
        std::filesystem::rename(tempPath, mdfNativePath(filename), error);
        if (error)
        {
            qWarning() << "MDF4 save could not replace" << filename << ":" << QString::fromStdString(error.message());
            ok = false;
        }
    }
    if (!ok) std::filesystem::remove(tempPath, error);
    if (ok && skipped > 0) qWarning() << "MDF4 save skipped" << skipped << "frames on a bus number outside 0-254";
    return ok;
}

bool FrameFileIO::loadMDF4File(QString filename, QVector<CANFrame>* frames)
{
    if (!isMDF4File(filename)) return false;
    installMdfLogSink();

    //build the frames on the side so a failed or partial parse never leaves half a file in the caller's list
    QVector<CANFrame> loaded;
    try
    {
        if (!loadMDF4Frames(filename, &loaded)) return false;
    }
    catch (const std::exception &e)
    {
        qWarning() << "MDF4 load failed:" << e.what();
        return false;
    }
    if (loaded.isEmpty()) return false;
    frames->append(loaded);
    return true;
}

#else

bool FrameFileIO::saveMDF4File(QString filename, const QVector<CANFrame>* frames)
{
    Q_UNUSED(filename);
    Q_UNUSED(frames);
    qDebug() << "MDF4 support was not compiled in";
    return false;
}

bool FrameFileIO::loadMDF4File(QString filename, QVector<CANFrame>* frames)
{
    Q_UNUSED(filename);
    Q_UNUSED(frames);
    qDebug() << "MDF4 support was not compiled in";
    return false;
}

#endif
