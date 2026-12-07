"""Build the pinned 7z library for the console without modifying the SDK."""
from pathlib import Path
import argparse, hashlib, json, os, subprocess, tarfile

p=argparse.ArgumentParser();p.add_argument('sdk',type=Path);p.add_argument('output',type=Path);a=p.parse_args()
root=Path(__file__).resolve().parents[1]
vendor=root/'src/vendor/libarchive';manifest=json.loads((vendor/'upstream.json').read_text())
source=vendor/('libarchive-'+manifest['version']+'.tar.xz')
assert hashlib.sha256(source.read_bytes()).hexdigest()==manifest['sha256'],'libarchive source digest mismatch'
out=a.output.resolve();out.mkdir(parents=True,exist_ok=True)
with tarfile.open(source) as bundle:bundle.extractall(out,filter='data')
src=out/('libarchive-'+manifest['version']);build=out/'build'
# Disk extraction APIs are not used; the console has no fchdir(). Build the
# archive library without those objects, and write vetted entries ourselves.
cmake=src/'CMakeLists.txt'
cmake.write_text(cmake.read_text()+"""
get_target_property(brerun_archive_sources archive_static SOURCES)
list(FILTER brerun_archive_sources EXCLUDE REGEX "archive_read_disk|archive_write")
foreach(brerun_source IN LISTS brerun_archive_sources)
  if(brerun_source MATCHES "archive_read_support_(format|filter)_" AND
     NOT brerun_source MATCHES "archive_read_support_(format_7zip|filter_none)[.]c")
    list(REMOVE_ITEM brerun_archive_sources ${brerun_source})
  endif()
endforeach()
set_property(TARGET archive_static PROPERTY SOURCES ${brerun_archive_sources})
""")
sdk=a.sdk.resolve();port=sdk/'portlibs/switch';compiler=sdk/'devkitA64/bin/aarch64-none-elf-gcc'
flags=f'-O2 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -ffunction-sections -fdata-sections -I{sdk}/libounce/include -ffile-prefix-map={out}=libarchive'
options=['cmake','-S',src,'-B',build,'-DCMAKE_SYSTEM_NAME=Generic','-DCMAKE_BUILD_TYPE=Release',
         '-DCMAKE_C_COMPILER='+str(compiler),'-DCMAKE_C_FLAGS='+flags,
         f'-DCMAKE_EXE_LINKER_FLAGS=-specs={sdk}/libounce/switch.specs -L{sdk}/libounce/lib',
         '-DCMAKE_C_STANDARD_LIBRARIES=-lnx -lm','-DCMAKE_REQUIRED_LIBRARIES='+str(sdk/'libounce/lib/libnx.a'),'-DBUILD_SHARED_LIBS=OFF',
         '-DCMAKE_FIND_ROOT_PATH='+str(port),'-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY',
         '-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY','-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY',
         '-DZLIB_LIBRARY='+str(port/'lib/libz.a'),'-DZLIB_INCLUDE_DIR='+str(port/'include'),
         '-DBZIP2_LIBRARIES='+str(port/'lib/libbz2.a'),'-DBZIP2_INCLUDE_DIR='+str(port/'include'),
         '-DLIBLZMA_LIBRARY='+str(port/'lib/liblzma.a'),'-DLIBLZMA_INCLUDE_DIR='+str(port/'include')]
for name in ['OPENSSL','NETTLE','MBEDTLS','LIBB2','LZ4','LZO','ZSTD','LIBXML2','EXPAT','WIN32_XMLLITE',
             'PCREPOSIX','PCRE2POSIX','CNG','TAR','CPIO','CAT','UNZIP','XATTR','ACL','ICONV','TEST','INSTALL']:
    options+=['-DENABLE_'+name+'=OFF']
env={**os.environ,'DEVKITPRO':str(sdk),'DEVKITA64':str(sdk/'devkitA64')}
subprocess.run(options,check=True,env=env)
config=(build/'config.h').read_text()
for required in ['HAVE_BZLIB_H', 'HAVE_LIBLZMA', 'HAVE_LZMA_H', 'HAVE_ZLIB_H']:
    assert '#define '+required+' 1' in config, 'Required 7z codec missing: '+required
subprocess.run(['cmake','--build',build,'--target','archive_static','--parallel',str(min(os.cpu_count() or 2,8))],check=True,env=env)
assert (build/'libarchive/libarchive.a').is_file()
print('Built pinned libarchive '+manifest['version']+' from verified source.')
