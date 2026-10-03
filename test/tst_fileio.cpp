#include <QtTest>
#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QTimer>
#include <QVector>

#include <numeric>

#include "tst_fileio.h"
#include "framefileio.h"

//every loader is a plain static so they can be driven straight from a table
typedef bool (*LoaderFn)(QString, QVector<CANFrame>*);

Q_DECLARE_METATYPE(LoaderFn)

void TestFileIO::initTestCase()
{
    QVERIFY2(mDir.isValid(), "could not create a temporary directory for the test corpus");
}

QString TestFileIO::path(const QString &name) const
{
    return mDir.path() + "/" + name;
}

void TestFileIO::writeFile(const QString &name, const QByteArray &data)
{
    QFile f(path(name));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
    f.close();
}

/***************************************************************************************************
 * good files still load
 **************************************************************************************************/

void TestFileIO::canDumpRoundTrip()
{
    writeFile("good.log",
              "(1609459200.000000) can0 123#DEADBEEF\n"
              "(1609459200.001000) can0 1F334455#0102030405060708\n");

    QVector<CANFrame> frames;
    QVERIFY(FrameFileIO::loadCanDumpFile(path("good.log"), &frames));
    QCOMPARE(frames.count(), 2);

    QCOMPARE(frames[0].frameId(), (quint32)0x123);
    QCOMPARE(frames[0].payload(), QByteArray::fromHex("deadbeef"));
    QCOMPARE(frames[0].hasExtendedFrameFormat(), false);

    QCOMPARE(frames[1].frameId(), (quint32)0x1F334455);
    QCOMPARE(frames[1].payload().length(), 8);
    //anything above the 11 bit range has to come back marked extended
    QCOMPARE(frames[1].hasExtendedFrameFormat(), true);
}

void TestFileIO::nativeCSVRoundTrip()
{
    //save then load through SavvyCAN's own format - the round trip has to preserve the frames
    QVector<CANFrame> out;
    for (int i = 0; i < 4; i++)
    {
        CANFrame f;
        f.setFrameId(0x100 + i);
        f.setExtendedFrameFormat(i % 2 == 1);
        f.setFrameType(QCanBusFrame::DataFrame);
        f.bus = 0;
        f.isReceived = true;
        f.setTimeStamp(QCanBusFrame::TimeStamp(0, 1000 * (i + 1)));
        f.setPayload(QByteArray::fromHex("0011223344556677").left(i + 1));
        out.append(f);
    }

    QVERIFY(FrameFileIO::saveNativeCSVFile(path("native.csv"), &out));

    QVector<CANFrame> in;
    QVERIFY(FrameFileIO::loadNativeCSVFile(path("native.csv"), &in));
    QCOMPARE(in.count(), out.count());
    for (int i = 0; i < in.count(); i++)
    {
        QCOMPARE(in[i].frameId(), out[i].frameId());
        QCOMPARE(in[i].payload(), out[i].payload());
        QCOMPARE(in[i].hasExtendedFrameFormat(), out[i].hasExtendedFrameFormat());
    }
}

void TestFileIO::crtdRoundTrip()
{
    //the loader treats the first line as a header and discards it, so a real file needs one
    writeFile("good.crtd", "1000.000 CXX SavvyCAN test\n"
                           "1000.000 R11 123 DE AD BE EF\n"
                           "1000.100 R11 456 01 02\n");
    QVector<CANFrame> frames;
    QVERIFY(FrameFileIO::loadCRTDFile(path("good.crtd"), &frames));
    QCOMPARE(frames.count(), 2);
    QCOMPARE(frames[0].frameId(), (quint32)0x123);
    QCOMPARE(frames[0].payload(), QByteArray::fromHex("deadbeef"));
    QCOMPARE(frames[1].payload(), QByteArray::fromHex("0102"));
}

/***************************************************************************************************
 * malformed text input
 **************************************************************************************************/

void TestFileIO::malformedTextFiles_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<LoaderFn>("loader");
    QTest::addColumn<QString>("name");

    //lines with fields missing, which used to index straight past the end of the token list
    const QByteArray shredded =
        "(1609459200.000000) can0\n"
        "(1609459200.000000)\n"
        "(bogus\n"
        "123#\n"
        "(1609459200.000000) can0 123#ZZZZ\n"
        "garbage line with no structure at all\n"
        "\n"
        "(1609459200.0000";

    const QByteArray csvish = "1000,123\n,\n123\n1000,123,00\nheader only,\n";
    const QByteArray crtdish = "1000.000 R11\nR11\n1000.000\nx\n";

    struct { const char *name; LoaderFn fn; } loaders[] = {
        {"canDump",    &FrameFileIO::loadCanDumpFile},
        {"crtd",       &FrameFileIO::loadCRTDFile},
        {"genericCSV", &FrameFileIO::loadGenericCSVFile},
        {"nativeCSV",  &FrameFileIO::loadNativeCSVFile},
        {"busmaster",  &FrameFileIO::loadLogFile},
        {"microchip",  &FrameFileIO::loadMicrochipFile},
        {"lawicel",    &FrameFileIO::loadLawicelFile},
        {"vectorTrace",&FrameFileIO::loadTraceFile},
        {"ixxat",      &FrameFileIO::loadIXXATFile},
        {"cando",      &FrameFileIO::loadCANDOFile},
        {"vehicleSpy", &FrameFileIO::loadVehicleSpyFile},
        {"cabana",     &FrameFileIO::loadCabanaFile},
        {"canopen",    &FrameFileIO::loadCANOpenFile},
        {"canalyzerASC",&FrameFileIO::loadCanalyzerASC},
        {"pcan",       &FrameFileIO::loadPCANFile},
        {"carbus",     &FrameFileIO::loadCARBUSAnalyzerFile},
        {"canhacker",  &FrameFileIO::loadCANHackerFile},
        {"clx000",     &FrameFileIO::loadCLX000File},
    };

    struct { const char *name; QByteArray data; } bodies[] = {
        {"shredded", shredded}, {"csvish", csvish}, {"crtdish", crtdish},
        {"empty", QByteArray()}, {"onlyNewlines", QByteArray("\n\n\n\n")},
        {"noTrailingNewline", QByteArray("(1609459200.000000) can0 123#DEAD")},
        {"binaryJunk", QByteArray::fromHex("00ff00ff00ff8080deadbeef")},
    };

    /* Every loader gets every body. Feeding a parser the wrong format on purpose is the point:
     * that is exactly what happens when a user picks the wrong entry in the file type list. */
    for (auto &l : loaders)
        for (auto &b : bodies)
            QTest::newRow(qPrintable(QString("%1-%2").arg(l.name).arg(b.name)))
                << b.data << l.fn << QString("%1_%2.log").arg(l.name).arg(b.name);
}

void TestFileIO::malformedTextFiles()
{
    QFETCH(QByteArray, content);
    QFETCH(LoaderFn, loader);
    QFETCH(QString, name);

    writeFile(name, content);

    /* The contract is only that the loader returns. Whether it rejects the file or manufactures
     * nonsense frames from nonsense input is not something we pin down here - not crashing,
     * hanging or reading out of bounds is. */
    QVector<CANFrame> frames;
    loader(path(name), &frames);
    QVERIFY(true);
}

/***************************************************************************************************
 * malformed binary input
 **************************************************************************************************/

void TestFileIO::malformedBinaryFiles_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<QString>("name");

    const quint32 BLF_SIG = 0x47474F4C;
    const quint32 OBJ_SIG = 0x4A424F4C;

    auto le32 = [](quint32 v) {
        QByteArray b;
        for (int i = 0; i < 4; i++) b.append((char)((v >> (8 * i)) & 0xFF));
        return b;
    };
    auto le16 = [](quint16 v) {
        QByteArray b;
        b.append((char)(v & 0xFF));
        b.append((char)((v >> 8) & 0xFF));
        return b;
    };
    auto blfHeader = [&]() { return le32(BLF_SIG) + QByteArray(140, 0); };
    auto objBase = [&](quint32 size, quint32 type) {
        return le32(OBJ_SIG) + le16(16) + le16(1) + le32(size) + le32(type);
    };
    auto containerHdr = [&](quint32 uncomp) {
        return le16(0) + QByteArray(6, 0) + le32(uncomp) + QByteArray(4, 0);
    };

    //an object claiming to be smaller than its own header - used to underflow into a wild read
    QTest::newRow("blf-undersized-object")
        << (blfHeader() + objBase(4, 10)) << QString("undersized.blf");

    /* An object inside a container claiming zero size. This is the exact shape that used to spin
     * the parser forever and hang the program. The inner stream has to be longer than the object
     * header for the processing loop to be entered at all. */
    {
        QByteArray inner = objBase(0, 1) + QByteArray(16, 0) + QByteArray(32, 0);
        QByteArray payload = containerHdr(inner.length()) + inner;
        QTest::newRow("blf-inner-zero-size")
            << (blfHeader() + objBase(16 + payload.length(), 10) + payload) << QString("innerzero.blf");
    }

    QTest::newRow("blf-truncated-header") << blfHeader().left(40) << QString("trunchdr.blf");
    QTest::newRow("blf-truncated-container")
        << (blfHeader() + objBase(4096, 10) + QByteArray(8, 0x11)) << QString("trunccont.blf");
    QTest::newRow("blf-garbage") << QByteArray(512, (char)0xA5) << QString("garbage.blf");

    //pcap: a classic capture whose packet is far too short for the fixed offsets the loader reads
    {
        QByteArray hdr = le32(0xA1B2C3D4) + le16(2) + le16(4) + le32(0) + le32(0) + le32(65535) + le32(227);
        QByteArray shortPkt = le32(1) + le32(0) + le32(2) + le32(2) + QByteArray::fromHex("0102");
        QTest::newRow("pcap-short-packet") << (hdr + shortPkt) << QString("shortpkt.pcap");
        QTest::newRow("pcap-header-only") << hdr << QString("hdronly.pcap");
        QByteArray liesPkt = le32(1) + le32(0) + le32(200) + le32(200) + QByteArray(10, (char)0xAA);
        QTest::newRow("pcap-truncated-payload") << (hdr + liesPkt) << QString("truncpay.pcap");
    }

    /* pcapng: a block declaring size zero. Seeking to "the next block" lands back on this one,
     * which used to loop forever. */
    {
        QByteArray ng = le32(0x0A0D0D0A) + le32(28) + QByteArray(20, 0);
        QByteArray zeroBlock = le32(0x01) + le32(0) + QByteArray(20, 0);
        QTest::newRow("pcapng-zero-block") << (ng + zeroBlock) << QString("zeroblock.pcapng");
        QTest::newRow("pcapng-truncated") << (le32(0x0A0D0D0A) + le32(28) + QByteArray(10, 0))
                                          << QString("truncng.pcapng");
    }

    //tesla AP records are fixed size; a file that isn't a whole multiple used to read stale stack
    QTest::newRow("teslaap-partial-record") << QByteArray(28 * 2 + 13, 0x22) << QString("partial.can");
    QTest::newRow("teslaap-one-byte") << QByteArray(1, 0x05) << QString("onebyte.can");

    //canserver: valid signature then a frame marker with the header cut short
    {
        QByteArray v2("CANSERVER_v2_CANSERVER");
        QTest::newRow("canserver-header-only") << v2 << QString("hdronly.cslog");
        QTest::newRow("canserver-truncated-frame")
            << (v2 + QByteArray::fromHex("CF") + QByteArray::fromHex("0102")) << QString("truncframe.cslog");
        QTest::newRow("canserver-truncated-mark")
            << (v2 + QByteArray::fromHex("CD")) << QString("truncmark.cslog");
        QTest::newRow("canserver-mark-lies")
            << (v2 + QByteArray::fromHex("CDFF") + QByteArray(4, 0x41)) << QString("marklies.cslog");
    }
}

void TestFileIO::malformedBinaryFiles()
{
    QFETCH(QByteArray, content);
    QFETCH(QString, name);

    writeFile(name, content);
    const QString p = path(name);

    /* Run every binary loader and detector against every corrupt file. A hang shows up as the
     * test timing out, a crash takes the runner down - either way it is unmistakable. */
    QVector<CANFrame> frames;

    frames.clear(); FrameFileIO::loadCanalyzerBLF(p, &frames);
    frames.clear(); FrameFileIO::loadWiresharkFile(p, &frames);
    frames.clear(); FrameFileIO::loadWiresharkSocketCANFile(p, &frames);
    frames.clear(); FrameFileIO::loadTeslaAPFile(p, &frames);
    frames.clear(); FrameFileIO::loadCANServerFile(p, &frames);

    FrameFileIO::isCanalyzerBLF(p);
    FrameFileIO::isWiresharkFile(p);
    FrameFileIO::isWiresharkSocketCANFile(p);
    FrameFileIO::isTeslaAPFile(p);
    FrameFileIO::isCANServerFile(p);

    QVERIFY(true);
}

void TestFileIO::blfContainerStillParses()
{
    /* A hand built but structurally valid BLF holding one CAN message inside an uncompressed
     * container. This is the regression guard for the hardening above: the size checks must
     * reject only malformed objects, never a real log. */
    auto le32 = [](quint32 v) {
        QByteArray b;
        for (int i = 0; i < 4; i++) b.append((char)((v >> (8 * i)) & 0xFF));
        return b;
    };
    auto le16 = [](quint16 v) {
        QByteArray b;
        b.append((char)(v & 0xFF));
        b.append((char)((v >> 8) & 0xFF));
        return b;
    };

    QByteArray blfHeader = le32(0x47474F4C) + QByteArray(140, 0);
    auto objBase = [&](quint32 size, quint32 type) {
        return le32(0x4A424F4C) + le16(16) + le16(1) + le32(size) + le32(type);
    };

    //BLF_CAN_OBJ: channel(2) flags(1) dlc(1) id(4) data(8)
    QByteArray canObj = le16(1) + QByteArray(1, 0) + QByteArray(1, 8) + le32(0x123)
                        + QByteArray::fromHex("0001020304050607");
    QByteArray inner = objBase(32 + canObj.length(), 1) + QByteArray(16, 0) + canObj;
    QByteArray payload = le16(0) + QByteArray(6, 0) + le32(inner.length()) + QByteArray(4, 0) + inner;
    QByteArray file = blfHeader + objBase(16 + payload.length(), 10) + payload;

    writeFile("valid.blf", file);

    QVector<CANFrame> frames;
    QVERIFY(FrameFileIO::loadCanalyzerBLF(path("valid.blf"), &frames));
    QCOMPARE(frames.count(), 1);
    QCOMPARE(frames[0].frameId(), (quint32)0x123);
    QCOMPARE(frames[0].payload(), QByteArray::fromHex("0001020304050607"));
}

/***************************************************************************************************
 * format detection probes
 **************************************************************************************************/

//the probes autodetect relies on to decide what a file is
typedef bool (*ProbeFn)(QString);

struct ProbeEntry { const char *name; ProbeFn fn; };

static QVector<ProbeEntry> allProbes()
{
    return {
        {"nativeCSV",    &FrameFileIO::isNativeCSVFile},
        {"genericCSV",   &FrameFileIO::isGenericCSVFile},
        {"busmaster",    &FrameFileIO::isLogFile},
        {"microchip",    &FrameFileIO::isMicrochipFile},
        {"vectorTrace",  &FrameFileIO::isTraceFile},
        {"canDump",      &FrameFileIO::isCanDumpFile},
        {"kvaser",       &FrameFileIO::isKvaserFile},
        {"cabana",       &FrameFileIO::isCabanaFile},
        {"cando",        &FrameFileIO::isCANDOFile},
        {"ixxat",        &FrameFileIO::isIXXATFile},
        {"canalyzerASC", &FrameFileIO::isCanalyzerASC},
        {"crtd",         &FrameFileIO::isCRTDFile},
        {"vehicleSpy",   &FrameFileIO::isVehicleSpyFile},
        {"carbus",       &FrameFileIO::isCARBUSAnalyzerFile},
        {"canhacker",    &FrameFileIO::isCANHackerFile},
        {"canopen",      &FrameFileIO::isCANOpenFile},
        {"pcan",         &FrameFileIO::isPCANFile},
        {"lawicel",      &FrameFileIO::isLawicelFile},
        {"teslaAP",      &FrameFileIO::isTeslaAPFile},
        {"clx000",       &FrameFileIO::isCLX000File},
        {"canserver",    &FrameFileIO::isCANServerFile},
        {"blf",          &FrameFileIO::isCanalyzerBLF},
        {"wireshark",    &FrameFileIO::isWiresharkFile},
        {"wiresharkSCAN",&FrameFileIO::isWiresharkSocketCANFile},
    };
}

void TestFileIO::probesRejectEmptyFile()
{
    /* An empty file is not any format. These probes used to start from "yes" and only say no on
     * contrary evidence, so a zero byte file matched nearly all of them and autodetect picked
     * whichever was tried first. */
    writeFile("empty.dat", QByteArray());

    foreach (const ProbeEntry &probe, allProbes())
    {
        QVERIFY2(!probe.fn(path("empty.dat")),
                 qPrintable(QString("%1 claimed an empty file as its own format").arg(probe.name)));
    }
}

void TestFileIO::probesRejectJunk()
{
    //random bytes are not a CAN log in any format either
    QByteArray junk;
    for (int i = 0; i < 512; i++) junk.append((char)((i * 37 + 11) & 0xFF));
    writeFile("junk.dat", junk);

    foreach (const ProbeEntry &probe, allProbes())
    {
        QVERIFY2(!probe.fn(path("junk.dat")),
                 qPrintable(QString("%1 claimed random bytes as its own format").arg(probe.name)));
    }
}

void TestFileIO::probesAcceptTheirOwnFormat()
{
    /* The other half of the contract: tightening the probes must not stop them recognising a real
     * file. Only the formats we can construct a genuine sample of by hand are checked here. */
    writeFile("real.log",
              "(1609459200.000000) can0 123#DEADBEEF\n"
              "(1609459200.001000) can0 456#0102030405060708\n");
    QVERIFY2(FrameFileIO::isCanDumpFile(path("real.log")), "candump probe rejected a real candump file");

    //a native CSV written by SavvyCAN itself must be recognised by SavvyCAN
    QVector<CANFrame> out;
    CANFrame f;
    f.setFrameId(0x123);
    f.setFrameType(QCanBusFrame::DataFrame);
    f.setExtendedFrameFormat(false);
    f.bus = 0;
    f.isReceived = true;
    f.setTimeStamp(QCanBusFrame::TimeStamp(0, 1000));
    f.setPayload(QByteArray::fromHex("deadbeef"));
    out.append(f);
    QVERIFY(FrameFileIO::saveNativeCSVFile(path("real.csv"), &out));
    QVERIFY2(FrameFileIO::isNativeCSVFile(path("real.csv")), "native CSV probe rejected our own output");
}

/***************************************************************************************************
 * ASAM MDF4 (.mf4)
 *
 * Only built into SavvyCAN when mdflib is (MDF4_SUPPORT, see mdf4.pri). Without it every slot below
 * skips itself. Timestamps follow SavvyCAN's convention: TimeStamp(0, total microseconds).
 **************************************************************************************************/

QString TestFileIO::copyFixture(const QString &fixture, const QString &asName)
{
    //mdflib reads from a real file, so the resource has to be written out first
    QFile res(":/mdf4/" + fixture);
    if (!res.open(QIODevice::ReadOnly)) return QString();
    const QByteArray data = res.readAll();
    res.close();

    const QString name = asName.isEmpty() ? QString("fixture_") + fixture : asName;
    QFile out(path(name));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QString();
    const bool written = (out.write(data) == data.size());
    out.close();
    return written ? path(name) : QString();
}

#ifdef MDF4_SUPPORT
namespace {

qint64 stampUs(const CANFrame &f)
{
    return f.timeStamp().seconds() * 1000000LL + f.timeStamp().microSeconds();
}

//same byte pattern make_fixtures.py uses, so payloads are easy to tell apart
QByteArray patternBytes(int len, int seed)
{
    QByteArray b;
    for (int i = 0; i < len; i++) b.append(static_cast<char>((i * 13 + seed * 7 + 1) & 0xFF));
    return b;
}

CANFrame dataFrame(qint64 us, int bus, quint32 id, bool ext, const QByteArray &payload, bool rx = true,
                   bool fd = false, bool brs = false, bool esi = false)
{
    CANFrame f;
    f.setFrameType(QCanBusFrame::DataFrame);
    f.setFrameId(id);
    f.setExtendedFrameFormat(ext);
    f.setPayload(payload);
    //order matters: clearing the FD flag also clears BRS and ESI, setting either of those sets FD
    f.setFlexibleDataRateFormat(fd || payload.size() > 8);
    f.setBitrateSwitch(brs);
    f.setErrorStateIndicator(esi);
    f.bus = bus;
    f.isReceived = rx;
    f.setTimeStamp(QCanBusFrame::TimeStamp(0, us));
    return f;
}

CANFrame remoteFrame(qint64 us, int bus, quint32 id, bool ext, int dlc, bool rx = true)
{
    CANFrame f;
    f.setFrameType(QCanBusFrame::RemoteRequestFrame);
    f.setFrameId(id);
    f.setExtendedFrameFormat(ext);
    f.setPayload(QByteArray(dlc, '\0'));   //how SavvyCAN carries the requested length
    f.bus = bus;
    f.isReceived = rx;
    f.setTimeStamp(QCanBusFrame::TimeStamp(0, us));
    return f;
}

CANFrame errorFrame(qint64 us, int bus, bool rx, const QByteArray &payload = QByteArray())
{
    CANFrame f;
    f.setFrameType(QCanBusFrame::ErrorFrame);
    f.setError(QCanBusFrame::BusError);
    f.setPayload(payload);
    f.bus = bus;
    f.isReceived = rx;
    f.setTimeStamp(QCanBusFrame::TimeStamp(0, us));
    return f;
}

char typeLetter(const CANFrame &f)
{
    switch (f.frameType())
    {
    case QCanBusFrame::DataFrame: return 'D';
    case QCanBusFrame::RemoteRequestFrame: return 'R';
    case QCanBusFrame::ErrorFrame: return 'E';
    default: return '?';
    }
}

QString describe(const CANFrame &f)
{
    return QString("t=%1 bus=%2 id=0x%3 ext=%4 type=%5 fd=%6 brs=%7 esi=%8 %9 data=%10")
        .arg(stampUs(f))
        .arg(f.bus)
        .arg(f.frameId(), 0, 16)
        .arg(f.hasExtendedFrameFormat() ? 1 : 0)
        .arg(QChar(QLatin1Char(typeLetter(f))))
        .arg(f.hasFlexibleDataRateFormat() ? 1 : 0)
        .arg(f.hasBitrateSwitch() ? 1 : 0)
        .arg(f.hasErrorStateIndicator() ? 1 : 0)
        .arg(QString(f.isReceived ? "Rx" : "Tx"))
        .arg(QString::fromLatin1(f.payload().toHex()));
}

/* Empty when the two frames match, otherwise says what differs. Error frames only have to keep
 * their type, bus, direction and time - the error class is allowed to come back coarser. */
QString frameDiff(const CANFrame &want, const CANFrame &got, bool compareTime = true)
{
    QStringList d;
    if (got.frameType() != want.frameType()) d << "frame type";
    if (got.bus != want.bus) d << "bus";
    if (got.isReceived != want.isReceived) d << "direction";
    if (compareTime && stampUs(got) != stampUs(want)) d << "timestamp";
    if (want.frameType() != QCanBusFrame::ErrorFrame)
    {
        if (got.frameId() != want.frameId()) d << "id";
        if (got.hasExtendedFrameFormat() != want.hasExtendedFrameFormat()) d << "extended flag";
        if (got.hasFlexibleDataRateFormat() != want.hasFlexibleDataRateFormat()) d << "FD flag";
        if (got.hasBitrateSwitch() != want.hasBitrateSwitch()) d << "BRS";
        if (got.hasErrorStateIndicator() != want.hasErrorStateIndicator()) d << "ESI";
        if (got.payload() != want.payload()) d << "payload";
    }
    if (d.isEmpty()) return QString();
    return QString("%1 differ\n   expected: %2\n   loaded:   %3").arg(d.join(QStringLiteral(", ")), describe(want), describe(got));
}

//index of the first frame that is earlier than the one before it, or -1 when in time order
int firstOutOfOrder(const QVector<CANFrame> &frames)
{
    for (int i = 1; i < frames.size(); i++)
        if (stampUs(frames[i]) < stampUs(frames[i - 1])) return i;
    return -1;
}

/* What the fixtures in data/mdf4 hold, copied from the <name>.expected.txt listings that
 * make_fixtures.py writes with asammdf and python-can (no mdflib involved). Bus is SavvyCAN's bus
 * number: python-can writes BusChannel 0-based, so bus = BusChannel there; the asammdf-built files
 * use 1-based BusChannel like SavvyCAN, CANedge and PEAK do, so bus = BusChannel - 1. */
struct FixtureFrame
{
    qint64 relUs;           //microseconds after the HD start time
    int bus;
    quint32 id;
    bool ext;
    char type;              //D data, R remote, E error
    bool fd, brs, esi;
    bool rx;
    const char *payloadHex; //remote frames: zero filled to the requested length
};

//python-can 4.6.1 MF4Writer, BusChannel 0-based (channel 0 and 1)
const FixtureFrame kPycanMixed[] = {
    {   1000, 0, 0x123,      false, 'D', false, false, false, true,  "DEADBEEF"},
    {   2500, 1, 0x18FEF100, true,  'D', false, false, false, true,  "0102030405060708"},
    {   4000, 0, 0x7FF,      false, 'R', false, false, false, true,  "00000000"},
    {   5125, 1, 0x321,      false, 'D', true,  true,  false, true,
        "0815222F3C495663707D8A97A4B1BECBD8E5F2FF0C192633404D5A6774818E9B"
        "A8B5C2CFDCE9F603101D2A3744515E6B7885929FACB9C6D3E0EDFA0714212E3B"},
    {   6250, 0, 0x1ABCDE,   true,  'D', true,  false, true,  true,  "0F1C293643505D6A7784919E"},
    {   7777, 1, 0x456,      false, 'D', false, false, false, false, "A1B2C3"},
    {   9001, 1, 0x0,        true,  'E', false, false, false, true,  ""},
    { 123457, 0, 0x7E8,      false, 'D', false, false, false, true,  "04410D3200000000"},
};

//DataLength holds DLC codes 9..15 behind a value-to-value table, BusChannel 1-based
const FixtureFrame kFdDlcTable[] = {
    {  10001, 0, 0x100,      false, 'D', true,  true,  false, true,  "4754616E7B8895A2AFBCC9D6"},
    {  20502, 1, 0x18DAF110, true,  'D', true,  false, false, true,  "4E5B6875828F9CA9B6C3D0DDEAF70411"},
    {  30003, 0, 0x101,      false, 'D', true,  true,  false, false, "55626F7C8996A3B0BDCAD7E4F1FE0B1825323F4C"},
    {  40504, 0, 0x102,      false, 'D', true,  false, false, true,
        "5C697683909DAAB7C4D1DEEBF805121F2C394653606D7A87"},
    {  50005, 1, 0x103,      false, 'D', true,  true,  true,  true,
        "63707D8A97A4B1BECBD8E5F2FF0C192633404D5A6774818E9BA8B5C2CFDCE9F6"},
    {  60506, 0, 0x1FFFFFFF, true,  'D', true,  true,  false, true,
        "6A7784919EABB8C5D2DFECF90613202D3A4754616E7B8895A2AFBCC9D6E3F0FD"
        "0A1724313E4B5865727F8C99A6B3C0CD"},
    {  70007, 1, 0x7FF,      false, 'D', true,  true,  false, true,
        "717E8B98A5B2BFCCD9E6F3000D1A2734414E5B6875828F9CA9B6C3D0DDEAF704"
        "111E2B3845525F6C798693A0ADBAC7D4E1EEFB0815222F3C495663707D8A97A4"},
    {  80508, 0, 0x200,      false, 'D', true,  true,  false, true,  "7885929FACB9"},
    {  90009, 1, 0x300,      false, 'D', false, false, false, true,  "7F8C99A6B3C0CDDA"},
};

//channels stored as BusChannel, IDE, ID, ... ; BusChannel 1-based
const FixtureFrame kIdeBeforeId[] = {
    {    500, 0, 0x7FF,      false, 'D', false, false, false, true,  "1122334455667788"},
    {   1500, 1, 0x1FFFFFFF, true,  'D', false, false, false, true,  "AABBCC"},
    {   2750, 0, 0x123,      true,  'D', false, false, false, false, "0102"},
    {   4000, 1, 0x0,        false, 'D', false, false, false, true,  ""},
};

//no IDE channel: anything above 0x7FF has to be extended; BusChannel 1-based
const FixtureFrame kNoIdeChannel[] = {
    { 100000, 0, 0x123,      false, 'D', false, false, false, true,  "01"},
    { 200000, 0, 0x18FEF100, true,  'D', false, false, false, true,  "FFEEDDCCBBAA9988"},
    { 300000, 1, 0x7FF,      false, 'D', false, false, false, true,  "0A0B"},
    { 400000, 1, 0x800,      true,  'D', false, false, false, true,  "0C0D0E"},
};

/* The expected frames of one fixture with absolute times filled in, empty for an unknown name.
 * pycan_mixed (and its 4.20 conversion) stores the HD start as a local wall clock time with no
 * zone (time_flags LOCAL_TIME), which the loader turns into UTC with this machine's zone - so the
 * expectation is computed the same way rather than hard-coded. The others carry UTC starts. */
QVector<CANFrame> fixtureExpectation(const QString &fixture)
{
    const FixtureFrame *table = nullptr;
    int count = 0;
    qint64 startUs = 0;
    if (fixture == "pycan_mixed.mf4" || fixture == "asammdf_420_remote_master.mf4")
    {
        table = kPycanMixed;
        count = int(sizeof(kPycanMixed) / sizeof(kPycanMixed[0]));
        startUs = QDateTime(QDate(2024, 6, 15), QTime(10, 20, 30)).toMSecsSinceEpoch() * 1000LL;
    }
    else if (fixture == "fd_dlc_table.mf4")
    {
        table = kFdDlcTable;
        count = int(sizeof(kFdDlcTable) / sizeof(kFdDlcTable[0]));
        startUs = 1700000000000000LL;   //2023-11-14 22:13:20 UTC
    }
    else if (fixture == "ide_before_id.mf4")
    {
        table = kIdeBeforeId;
        count = int(sizeof(kIdeBeforeId) / sizeof(kIdeBeforeId[0]));
        startUs = 1704164645000000LL;   //2024-01-02 03:04:05 UTC, stored with a +01:00 zone offset
    }
    else if (fixture == "no_ide_channel.mf4")
    {
        table = kNoIdeChannel;
        count = int(sizeof(kNoIdeChannel) / sizeof(kNoIdeChannel[0]));
        startUs = 1700000000000000LL;
    }

    QVector<CANFrame> frames;
    for (int i = 0; i < count; i++)
    {
        const FixtureFrame &w = table[i];
        const QByteArray payload = QByteArray::fromHex(QByteArray(w.payloadHex));
        const qint64 t = startUs + w.relUs;
        if (w.type == 'R') frames.append(remoteFrame(t, w.bus, w.id, w.ext, int(payload.size()), w.rx));
        else if (w.type == 'E') frames.append(errorFrame(t, w.bus, w.rx));
        else frames.append(dataFrame(t, w.bus, w.id, w.ext, payload, w.rx, w.fd, w.brs, w.esi));
    }
    return frames;
}

//2023-11-14 22:13:20.123456 UTC - comfortably "absolute" for the saver
const qint64 kEpochBaseUs = 1700000000123456LL;

/* autoDetectLoadFile reports "format not recognised" with a modal QMessageBox. Keep one of these
 * alive around the call so a headless or CI run closes that dialog instead of waiting on it forever. */
class ModalDismisser
{
public:
    ModalDismisser()
    {
        mTimer.setInterval(20);
        QObject::connect(&mTimer, &QTimer::timeout, []() {
            QWidget *w = QApplication::activeModalWidget();
            if (!w) return;
            if (QDialog *dlg = qobject_cast<QDialog *>(w)) dlg->reject();
            else w->close();
        });
        mTimer.start();
    }

private:
    QTimer mTimer;
};

} // namespace
#endif // MDF4_SUPPORT

void TestFileIO::mdf4RoundTrip()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    QVector<CANFrame> sorted;
    qint64 t = kEpochBaseUs;
    auto at = [&t](qint64 step) { t += step; return t; };

    //classic frames, DLC 0..8, alternating standard and extended, spread over buses 0..3
    for (int n = 0; n <= 8; n++)
    {
        const bool ext = (n % 2) == 1;
        sorted.append(dataFrame(at(n == 0 ? 0 : 1000 + 7 * n), n % 4, ext ? 0x18DA0000u + n : 0x100u + n, ext,
                                patternBytes(n, n), n != 3 && n != 6));
    }
    //identifier edge cases
    sorted.append(dataFrame(at(1250), 1, 0x7FF, false, patternBytes(8, 20)));       //largest standard ID
    sorted.append(dataFrame(at(1250), 2, 0x1FFFFFFF, true, patternBytes(8, 21)));   //largest extended ID
    sorted.append(dataFrame(at(1250), 3, 0x5, true, patternBytes(2, 22)));          //extended, small ID
    sorted.append(dataFrame(at(1250), 0, 0x0, false, patternBytes(1, 23)));
    //CAN FD, every length above 8; BRS on every other one, ESI on one, one sent rather than received
    const int fdLengths[] = {12, 16, 20, 24, 32, 48, 64};
    for (int k = 0; k < 7; k++)
    {
        const bool ext = (k % 3) == 0;
        sorted.append(dataFrame(at(333 + k), k % 4, ext ? 0x1F000000u + k : 0x200u + k, ext,
                                patternBytes(fdLengths[k], 30 + k), k != 5, true, (k % 2) == 0, k == 4));
    }
    //FD frames that fit in 8 bytes - only the FD flag says what they are
    sorted.append(dataFrame(at(500), 3, 0x210, false, patternBytes(5, 40), true, true, true));
    sorted.append(dataFrame(at(500), 0, 0x18FF0011, true, patternBytes(8, 41), true, true, false));
    //remote frames keep their requested length
    sorted.append(remoteFrame(at(750), 1, 0x7DF, false, 4));
    sorted.append(remoteFrame(at(750), 2, 0x18DB33F1, true, 8, false));
    //the highest bus number SavvyCAN can store
    sorted.append(dataFrame(at(900), 254, 0x3FF, false, patternBytes(4, 45)));
    //an hour later, so nothing narrower than 64 bits can be holding the time
    sorted.append(dataFrame(at(3600LL * 1000000LL + 1), 3, 0x123, false, patternBytes(3, 50), false));

    //save them out of time order: the earliest frame is not the first one in the vector
    const int n = sorted.size();
    int step = 7;
    while (std::gcd(step, n) != 1) step++;
    QVector<CANFrame> out;
    for (int i = 0; i < n; i++) out.append(sorted[(i * step + 3) % n]);
    QVERIFY(firstOutOfOrder(out) > 0);
    QVERIFY(stampUs(out.first()) != kEpochBaseUs);

    QVERIFY(FrameFileIO::saveMDF4File(path("mdf4_roundtrip.mf4"), &out));

    QVector<CANFrame> in;
    QVERIFY(FrameFileIO::loadMDF4File(path("mdf4_roundtrip.mf4"), &in));
    QCOMPARE(in.count(), n);
    QCOMPARE(firstOutOfOrder(in), -1);
    for (int i = 0; i < n; i++)
    {
        //absolute epoch times have to survive to the microsecond
        const QString diff = frameDiff(sorted[i], in[i]);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }
#endif
}

void TestFileIO::mdf4RelativeTimestamps()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    /* Most loaders hand SavvyCAN times relative to the start of the capture. Those cannot be stored
     * as absolute times, so the file gets anchored to the wall clock and only the spacing between
     * frames has to survive - exactly, down to the microsecond. */
    const qint64 rel[] = {1500, 1501, 2499, 250000, 1000001, 3333333, 4999999, 5000000};
    const int n = int(sizeof(rel) / sizeof(rel[0]));
    QVector<CANFrame> out;
    for (int i = 0; i < n; i++)
        out.append(dataFrame(rel[i], i % 2, 0x300 + i, false, patternBytes(i + 1, i)));

    const qint64 savedAtUs = QDateTime::currentMSecsSinceEpoch() * 1000LL;
    QVERIFY(FrameFileIO::saveMDF4File(path("mdf4_relative.mf4"), &out));

    QVector<CANFrame> in;
    QVERIFY(FrameFileIO::loadMDF4File(path("mdf4_relative.mf4"), &in));
    QCOMPARE(in.count(), n);
    for (int i = 0; i < n; i++)
    {
        const QString diff = frameDiff(out[i], in[i], false);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
        QCOMPARE(stampUs(in[i]) - stampUs(in[0]), rel[i] - rel[0]);
    }

    //anchored to the clock at save time, not left sitting in January 1970
    const qint64 dayUs = 24LL * 3600LL * 1000000LL;
    QVERIFY2(qAbs(stampUs(in[0]) - savedAtUs) < dayUs,
             qPrintable(QString("first frame loaded at %1 us, saved at about %2 us").arg(stampUs(in[0])).arg(savedAtUs)));
#endif
}

void TestFileIO::mdf4OverwriteReplacesFile()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    //a big file first, then a much smaller one over the top: nothing of the first may survive
    QVector<CANFrame> big;
    for (int i = 0; i < 120; i++)
        big.append(dataFrame(kEpochBaseUs + i * 1000LL, i % 4, 0x400 + i, false, patternBytes(64, i), true, true, true));
    QVector<CANFrame> small;
    small.append(dataFrame(kEpochBaseUs + 5000000LL, 0, 0x7A, false, QByteArray::fromHex("0102")));
    small.append(dataFrame(kEpochBaseUs + 5000100LL, 1, 0x18FEF100, true, QByteArray::fromHex("0A0B0C0D0E0F1011")));
    small.append(remoteFrame(kEpochBaseUs + 5000200LL, 2, 0x7DF, false, 4));

    const QString file = path("mdf4_overwrite.mf4");
    QVERIFY(FrameFileIO::saveMDF4File(file, &big));
    const qint64 bigSize = QFileInfo(file).size();
    QVERIFY(FrameFileIO::saveMDF4File(file, &small));
    QVERIFY2(QFileInfo(file).size() < bigSize, "the second save left the file at least as big as the first");

    QVector<CANFrame> in;
    QVERIFY(FrameFileIO::loadMDF4File(file, &in));
    QCOMPARE(in.count(), small.count());
    for (int i = 0; i < in.count(); i++)
    {
        const QString diff = frameDiff(small[i], in[i]);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }
#endif
}

void TestFileIO::mdf4NonAsciiPath()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    //u-umlaut and a CJK character: needs a UTF-16 aware open on Windows, not the ANSI code page
    const QString name = QString("nonascii_m") + QChar(0x00FC) + QString("nchen_") + QChar(0x65E5) + QString(".mf4");
    QVector<CANFrame> out;
    out.append(dataFrame(kEpochBaseUs, 0, 0x123, false, QByteArray::fromHex("DEADBEEF")));
    out.append(dataFrame(kEpochBaseUs + 2500, 1, 0x18FEF100, true, patternBytes(20, 3), true, true, true));

    QVERIFY(FrameFileIO::saveMDF4File(path(name), &out));
    QVERIFY2(QFile::exists(path(name)), "saved file is not under the name it was given");
    //...and not also under a mangled one
    QCOMPARE(QDir(mDir.path()).entryList(QStringList() << "nonascii_*", QDir::Files), QStringList() << name);

    QVector<CANFrame> in;
    QVERIFY(FrameFileIO::loadMDF4File(path(name), &in));
    QCOMPARE(in.count(), out.count());
    for (int i = 0; i < in.count(); i++)
    {
        const QString diff = frameDiff(out[i], in[i]);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }
#endif
}

void TestFileIO::mdf4ErrorFrames()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    //error frames go to their own CAN_ErrorFrame group and must not come back as data frames with ID 0
    QVector<CANFrame> out;
    out.append(dataFrame(kEpochBaseUs, 0, 0x100, false, QByteArray::fromHex("01")));
    out.append(errorFrame(kEpochBaseUs + 100, 1, true));
    out.append(dataFrame(kEpochBaseUs + 200, 1, 0x101, false, QByteArray::fromHex("0202")));
    out.append(errorFrame(kEpochBaseUs + 300, 2, false, QByteArray::fromHex("0000080000000000")));
    out.append(dataFrame(kEpochBaseUs + 400, 3, 0x18FEF100, true, QByteArray::fromHex("030303")));

    QVERIFY(FrameFileIO::saveMDF4File(path("mdf4_errorframes.mf4"), &out));

    QVector<CANFrame> in;
    QVERIFY(FrameFileIO::loadMDF4File(path("mdf4_errorframes.mf4"), &in));
    QCOMPARE(in.count(), out.count());
    QVERIFY2(in[1].frameType() == QCanBusFrame::ErrorFrame, qPrintable("frame 1 is not an error frame: " + describe(in[1])));
    QVERIFY2(in[3].frameType() == QCanBusFrame::ErrorFrame, qPrintable("frame 3 is not an error frame: " + describe(in[3])));
    for (int i = 0; i < in.count(); i++)
    {
        const QString diff = frameDiff(out[i], in[i]);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }
#endif
}

void TestFileIO::mdf4RejectsJunk_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("autodetect");

    //deterministic noise, so a failure reproduces
    auto noise = [](int len, quint32 seed) {
        QByteArray b;
        quint32 x = seed;
        for (int i = 0; i < len; i++)
        {
            x = x * 1103515245u + 12345u;
            b.append(static_cast<char>((x >> 16) & 0xFF));
        }
        return b;
    };
    auto le = [](quint64 v, int bytes) {
        QByteArray b;
        for (int i = 0; i < bytes; i++) b.append(static_cast<char>((v >> (8 * i)) & 0xFF));
        return b;
    };

    //a well formed 64 byte MDF 4.10 identification block
    const QByteArray idBlock = QByteArray("MDF     4.10    SavvyTst", 24) + QByteArray(4, '\0') + le(410, 2)
                               + QByteArray(30, '\0') + le(0, 2) + le(0, 2);

    QTest::newRow("empty") << QByteArray() << QString("junk_empty.mf4") << false;
    QTest::newRow("16-bytes-noise") << noise(16, 1) << QString("junk_16.mf4") << false;
    QTest::newRow("63-bytes-noise") << noise(63, 2) << QString("junk_63.mf4") << false;
    QTest::newRow("4k-noise") << noise(4096, 3) << QString("junk_4k.mf4") << false;
    QTest::newRow("csv-named-mf4")
        << QByteArray("Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2\n1000,00000123,false,Rx,0,2,DE,AD\n")
        << QString("junk_csv.mf4") << false;
    QTest::newRow("mdf-magic-then-garbage")
        << (QByteArray("MDF     ") + noise(600, 4)) << QString("junk_magic.mf4") << false;
    QTest::newRow("unfinished-magic-then-garbage")
        << (QByteArray("UnFinMF 4.10    ") + noise(600, 5)) << QString("junk_unfin.mf4") << false;
    QTest::newRow("id-block-only") << idBlock << QString("junk_idonly.mf4") << false;
    //an HD block claiming an absurd size and link count
    QTest::newRow("id-block-hostile-hd")
        << (idBlock + QByteArray("##HD") + QByteArray(4, '\0') + le(0x7FFFFFFFFFFFFFFFULL, 8)
            + le(0x0FFFFFFFFFFFFFFFULL, 8) + noise(64, 6))
        << QString("junk_hostilehd.mf4") << false;
    //a plausible HD block whose links all point far past the end of the file
    {
        QByteArray hd = QByteArray("##HD") + QByteArray(4, '\0') + le(24 + 6 * 8 + 32, 8) + le(6, 8);
        for (int i = 0; i < 6; i++) hd += le(0x0000FFFFFFFF0000ULL, 8);
        hd += QByteArray(32, '\0');
        QTest::newRow("id-block-hd-links-past-eof") << (idBlock + hd) << QString("junk_links.mf4") << false;
    }
    //autodetect must not claim an empty file either
    QTest::newRow("autodetect-empty-txt") << QByteArray() << QString("junk_empty.txt") << true;
}

void TestFileIO::mdf4RejectsJunk()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    QFETCH(QByteArray, content);
    QFETCH(QString, name);
    QFETCH(bool, autodetect);

    writeFile(name, content);
    QVector<CANFrame> frames;
    ModalDismisser dismisser;
    const bool ok = autodetect ? FrameFileIO::autoDetectLoadFile(path(name), &frames)
                               : FrameFileIO::loadMDF4File(path(name), &frames);
    QVERIFY2(!ok, "junk was accepted as a log file");
    QVERIFY2(frames.isEmpty(), "frames were made up from junk");
#endif
}

void TestFileIO::mdf4TruncatedFileDoesNotCrash()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    QVector<CANFrame> out;
    for (int i = 0; i < 200; i++)
    {
        const qint64 t = kEpochBaseUs + i * 1000LL + (i % 7);
        if (i % 25 == 24) out.append(remoteFrame(t, i % 2, 0x700 + i % 0x100, false, 2));
        else if (i % 10 == 9) out.append(dataFrame(t, i % 2, 0x500 + i, false, patternBytes(64, i), true, true, true));
        else out.append(dataFrame(t, i % 2, 0x100 + i, (i % 3) == 0, patternBytes(8, i)));
    }
    QVERIFY(FrameFileIO::saveMDF4File(path("mdf4_trunc_full.mf4"), &out));

    QFile f(path("mdf4_trunc_full.mf4"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray full = f.readAll();
    f.close();
    QVERIFY(full.size() > 1000);

    QHash<qint64, int> byTime;
    for (int i = 0; i < out.count(); i++) byTime.insert(stampUs(out[i]), i);

    const int size = int(full.size());
    const int cuts[] = {64, 100, size / 4, size / 2, size * 3 / 4, size - 8};
    for (int cut : cuts)
    {
        const QString name = QString("mdf4_trunc_%1.mf4").arg(cut);
        writeFile(name, full.left(cut));

        //returning at all is the main point; failing to load is fine
        QVector<CANFrame> in;
        if (!FrameFileIO::loadMDF4File(path(name), &in)) continue;

        //...but anything it does return has to be real frames from the original file
        QVERIFY2(!in.isEmpty(), qPrintable(QString("cut at %1: reported success with no frames").arg(cut)));
        QVERIFY2(in.count() <= out.count(), qPrintable(QString("cut at %1: %2 frames from a file of %3")
                                                      .arg(cut).arg(in.count()).arg(out.count())));
        for (int i = 0; i < in.count(); i++)
        {
            const auto it = byTime.constFind(stampUs(in[i]));
            QVERIFY2(it != byTime.constEnd(), qPrintable(QString("cut at %1: frame %2 was never saved: %3")
                                                         .arg(cut).arg(i).arg(describe(in[i]))));
            const QString diff = frameDiff(out[it.value()], in[i]);
            QVERIFY2(diff.isEmpty(), qPrintable(QString("cut at %1, frame %2: %3").arg(cut).arg(i).arg(diff)));
        }
    }
#endif
}

void TestFileIO::mdf4KeepsExistingFramesOnFailure()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    //a perfectly valid MF4 that just has no CAN bus logging in it
    const QString file = copyFixture("signals_only.mf4");
    QVERIFY2(!file.isEmpty(), "could not copy :/mdf4/signals_only.mf4 out of the resources");

    QVector<CANFrame> frames;
    frames.append(dataFrame(10, 0, 0x1, false, QByteArray::fromHex("01")));
    frames.append(dataFrame(20, 1, 0x2, true, QByteArray::fromHex("0202")));
    frames.append(remoteFrame(30, 2, 0x3, false, 3));
    const QVector<CANFrame> before = frames;

    QVERIFY2(!FrameFileIO::loadMDF4File(file, &frames), "a file without CAN groups was reported as loaded");
    QCOMPARE(frames.count(), before.count());
    for (int i = 0; i < frames.count(); i++)
    {
        const QString diff = frameDiff(before[i], frames[i]);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }

    QVector<CANFrame> empty;
    QVERIFY(!FrameFileIO::loadMDF4File(file, &empty));
    QVERIFY(empty.isEmpty());
#endif
}

void TestFileIO::mdf4AppendsAfterExistingFrames()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    //loading adds to what is already there: the old frames stay first and untouched
    const QString file = copyFixture("ide_before_id.mf4");
    QVERIFY2(!file.isEmpty(), "could not copy :/mdf4/ide_before_id.mf4 out of the resources");
    const QVector<CANFrame> want = fixtureExpectation("ide_before_id.mf4");

    QVector<CANFrame> frames;
    frames.append(dataFrame(kEpochBaseUs + 90000000LL, 3, 0x7E0, false, QByteArray::fromHex("0201")));
    frames.append(dataFrame(kEpochBaseUs + 90001000LL, 3, 0x7E8, false, QByteArray::fromHex("0641")));
    const QVector<CANFrame> before = frames;

    QVERIFY(FrameFileIO::loadMDF4File(file, &frames));
    QCOMPARE(frames.count(), before.count() + want.count());
    for (int i = 0; i < frames.count(); i++)
    {
        const CANFrame &expected = (i < before.count()) ? before[i] : want[i - before.count()];
        const QString diff = frameDiff(expected, frames[i]);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }
#endif
}

void TestFileIO::mdf4Fixtures_data()
{
    QTest::addColumn<QString>("fixture");

    //python-can 4.6.1, 0-based BusChannel, remote/FD/BRS/ESI/Tx/error frames, local time start
    QTest::newRow("pycan_mixed") << QString("pycan_mixed.mf4");
    //the same file converted by asammdf to MDF 4.20: time stamps live in a remote master CG
    QTest::newRow("asammdf_420_remote_master") << QString("asammdf_420_remote_master.mf4");
    //DataLength behind a value-to-value table (raw DLC 9..15), 64 byte DataBytes with filler
    QTest::newRow("fd_dlc_table") << QString("fd_dlc_table.mf4");
    //IDE listed before ID - an exact channel lookup must not confuse the two
    QTest::newRow("ide_before_id") << QString("ide_before_id.mf4");
    //no IDE channel at all
    QTest::newRow("no_ide_channel") << QString("no_ide_channel.mf4");
}

void TestFileIO::mdf4Fixtures()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    QFETCH(QString, fixture);

    const QVector<CANFrame> want = fixtureExpectation(fixture);
    QVERIFY2(!want.isEmpty(), "no expectation written down for this fixture");

    const QString file = copyFixture(fixture);
    QVERIFY2(!file.isEmpty(), qPrintable("could not copy :/mdf4/" + fixture + " out of the resources"));

    QVector<CANFrame> got;
    QVERIFY(FrameFileIO::loadMDF4File(file, &got));
    QCOMPARE(got.count(), want.count());
    QCOMPARE(firstOutOfOrder(got), -1);

    //fields and relative times first: a wrong time zone should not hide a wrong payload
    for (int i = 0; i < got.count(); i++)
    {
        const QString diff = frameDiff(want[i], got[i], false);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
        QVERIFY2(stampUs(got[i]) - stampUs(got[0]) == stampUs(want[i]) - stampUs(want[0]),
                 qPrintable(QString("frame %1 loaded %2 us after the first frame, expected %3 us")
                            .arg(i).arg(stampUs(got[i]) - stampUs(got[0])).arg(stampUs(want[i]) - stampUs(want[0]))));
    }

    //then the absolute times, to the microsecond
    QVERIFY2(stampUs(got[0]) > 0, "no real timestamps were loaded");
    for (int i = 0; i < got.count(); i++)
    {
        QVERIFY2(stampUs(got[i]) == stampUs(want[i]),
                 qPrintable(QString("frame %1 loaded at %2 us since the epoch, expected %3 (off by %4 s)")
                            .arg(i).arg(stampUs(got[i])).arg(stampUs(want[i]))
                            .arg(double(stampUs(got[i]) - stampUs(want[i])) / 1e6)));
    }
#endif
}

void TestFileIO::mdf4AutodetectAnyExtension()
{
#ifndef MDF4_SUPPORT
    QSKIP("built without MDF4 (.mf4) support");
#else
    //our own file under an extension nothing else claims
    QVector<CANFrame> out;
    out.append(dataFrame(kEpochBaseUs, 0, 0x123, false, QByteArray::fromHex("DEADBEEF")));
    out.append(dataFrame(kEpochBaseUs + 1000, 1, 0x18FEF100, true, patternBytes(8, 1)));
    out.append(dataFrame(kEpochBaseUs + 2000, 2, 0x321, false, patternBytes(32, 2), true, true, true));
    out.append(remoteFrame(kEpochBaseUs + 3000, 0, 0x7DF, false, 4));
    out.append(dataFrame(kEpochBaseUs + 4000, 3, 0x456, false, patternBytes(3, 3), false));
    QVERIFY(FrameFileIO::saveMDF4File(path("mdf4_autodetect.bin"), &out));

    ModalDismisser dismisser;   //in case it is not recognised
    QVector<CANFrame> in;
    QVERIFY2(FrameFileIO::autoDetectLoadFile(path("mdf4_autodetect.bin"), &in), "MF4 saved as .bin was not recognised");
    QCOMPARE(in.count(), out.count());
    for (int i = 0; i < in.count(); i++)
    {
        const QString diff = frameDiff(out[i], in[i], false);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
        QCOMPARE(stampUs(in[i]) - stampUs(in[0]), stampUs(out[i]) - stampUs(out[0]));
    }

    //a file written by another tool, with no extension at all
    const QString file = copyFixture("pycan_mixed.mf4", "mdf4_autodetect_noext");
    QVERIFY2(!file.isEmpty(), "could not copy :/mdf4/pycan_mixed.mf4 out of the resources");
    const QVector<CANFrame> want = fixtureExpectation("pycan_mixed.mf4");
    QVector<CANFrame> fx;
    QVERIFY2(FrameFileIO::autoDetectLoadFile(file, &fx), "python-can MF4 without an extension was not recognised");
    QCOMPARE(fx.count(), want.count());
    for (int i = 0; i < fx.count(); i++)
    {
        const QString diff = frameDiff(want[i], fx[i], false);
        QVERIFY2(diff.isEmpty(), qPrintable(QString("frame %1: %2").arg(i).arg(diff)));
    }
#endif
}
