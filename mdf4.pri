#ASAM MDF4 (.mf4) load/save support, shared by SavvyCAN.pro and test/test.pro.
#
#It needs the mdflib submodule checked out and built as a static library in
#third_party/mdflib/build (tools/build_mdflib.ps1 on windows, tools/build_mdflib.sh
#elsewhere). Once the library is there MDF4 turns itself on, so a plain qmake picks
#it up - re-run qmake and rebuild from clean after building mdflib. CONFIG+=mdf4
#forces it on, CONFIG+=nomdf4 forces it off. Without it SavvyCAN simply does not
#offer .mf4 in the file dialogs.

MDFLIB_DIR = $$PWD/third_party/mdflib
MDFLIB_LIB = $$MDFLIB_DIR/build/mdflib/libmdf.a

#the library is built with GCC/libstdc++ (or Apple clang on macOS), which other kits
#such as MSVC or llvm-mingw cannot link against, so only those kits turn it on by themselves
win32-g++|linux-g++*|macx-clang* {
   exists($$MDFLIB_LIB): CONFIG += mdf4
}
nomdf4: CONFIG -= mdf4

mdf4 {
   DEFINES += MDF4_SUPPORT
   INCLUDEPATH += $$MDFLIB_DIR/include
   LIBS += -L$$MDFLIB_DIR/build/mdflib -lmdf
   #relink when the library is rebuilt
   exists($$MDFLIB_LIB): PRE_TARGETDEPS += $$MDFLIB_LIB

   #mdflib does not carry zlib and expat inside it, they have to come after it on the link line.
   #tools/build_mdflib.ps1 records the ones it built against, otherwise the defaults are where the
   #MinGW-Builds toolchain SavvyCAN is built with keeps its static copies. MDF4_ZLIB_DIR=... and
   #MDF4_EXPAT_DIR=... on the qmake line override both.
   win32-g++ {
      exists($$MDFLIB_DIR/build/mdf4_paths.pri): include($$MDFLIB_DIR/build/mdf4_paths.pri)
      isEmpty(MDF4_ZLIB_DIR): MDF4_ZLIB_DIR = "C:/Program Files/mingw64/x86_64-w64-mingw32/lib"
      isEmpty(MDF4_EXPAT_DIR): MDF4_EXPAT_DIR = "C:/Program Files/mingw64/opt/lib"
      LIBS += -L$$shell_quote($$MDF4_ZLIB_DIR) -lz
      LIBS += -L$$shell_quote($$MDF4_EXPAT_DIR) -lexpat
   } else {
      LIBS += -lz -lexpat
   }
   message("ASAM MDF4 (.mf4) support: ON")
} else {
   !nomdf4: exists($$MDFLIB_LIB): message("ASAM MDF4 (.mf4) support: OFF - $$MDFLIB_LIB was built for another toolchain, CONFIG+=mdf4 forces it on")
   else: !nomdf4: message("ASAM MDF4 (.mf4) support: OFF - run tools/build_mdflib.ps1 (or .sh) to build mdflib, CONFIG+=nomdf4 silences this")
}
