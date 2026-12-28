"""Exercise the same counters, threaded callbacks and log viewer as the Direct build."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    retry = Path(tmp)/'fault'
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie',
                    '-Isrc','tests/direct_fault.c','-o',retry],cwd=repo,check=True)
    subprocess.run([retry],check=True,timeout=10)
    exe = Path(tmp)/'media'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-pthread','-Isrc',
                    'tests/direct_media.c','src/switch1/direct_media.c',
                    'src/diagnostic_log.c','-o',exe], cwd=repo, check=True)
    for i, case in enumerate(('accepted', 'released', 'rejected', 'blocked and resumed',
                              'start error', 'placeholder copy', 'no presentation',
                              'short read', 'failed read', 'audio only')):
        subprocess.run([exe,str(i)],check=True,timeout=10)
        print('PASS',case,flush=True)

    player = Path(tmp)/'player'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-pthread','-Isrc',
                    'tests/direct_player.c','src/switch1/direct_player.c',
                    '-o',player], cwd=repo, check=True)
    subprocess.run([player],check=True,timeout=10)
    subprocess.run([player,'video-stall'],check=True,timeout=10)

    vp9 = Path(tmp)/'vp9'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-Isrc',
                    'tests/direct_vp9.c','src/switch1/direct_vp9.c','-pthread','-lavcodec','-lavutil','-o',vp9],cwd=repo,check=True)
    build='0123456789ABCDEF0123456789ABCDEF01234567'
    def movie_log(name, limit, tail):
        path=Path(tmp)/name
        path.write_text(f"[game] main: test, build {build})\n"
                        f"[nx2] memory for graphics in this program: started over has {limit} MB\n"
                        "[movie] VP9 format=3 mode=2 methods=7ff transfer=0\n"+tail)
        return path
    failed=movie_log('low.txt',64,'[movie] VP9 SDK output FA66F\n[player] video-out wakes=1 first=91\n[media] state=no-start\n')
    good=movie_log('large.txt',128,'[media] state=released\n')
    # Native failure enables hardware retry only on the same host.
    failed.write_text('[movie] host=1234\n'+failed.read_text())
    subprocess.run([vp9,build,failed,good],check=True,timeout=10)

    host=Path(tmp)/'host.txt'
    anonymous=Path(tmp)/'unknown.txt'
    anonymous.write_text(failed.read_text().split('\n',1)[1])
    host.write_text(failed.read_text().replace('[movie] VP9 SDK output',
                    '[movie] VP9 SDK RAM selected\n[movie] VP9 SDK output'))
    subprocess.run([vp9,build,failed,anonymous,host],check=True,timeout=10)
    subprocess.run([vp9,build,host],check=True,timeout=10)

    retry=movie_log('retry.txt',64,'[movie] VP9 software retry after hardware FA66F\n'
                    '[movie] VP9 decoder threads=3\n[movie] VP9 first software frame decoded\n'
                    '[movie] VP9 transfer texture delivered\n[media] state=released\n')
    base='[movie] host=1234\n'+retry.read_text()
    exhausted=base+'[movie] VP9 transfer failed at software packet rc=fffffff4\n'
    retry.write_text(exhausted)
    single,broken,capped=[Path(tmp)/name for name in ('single','broken','capped')]
    single.write_text(exhausted.replace('threads=3','threads=1'))
    broken.write_text(exhausted+'[media] state=read-error\n')
    capped.write_text(base.replace('threads=3','threads=2')+'[movie] VP9 reduced workers=2\n')
    subprocess.run([vp9,build,retry,failed,single,broken,capped],check=True,timeout=10)

    # Compare NV12 planes against a separate VP9 decoder, including chroma.
    clip=Path(tmp)/'test.ivf'
    pixels=Path(tmp)/'reference.nv12'
    cmd=['ffmpeg','-hide_banner','-loglevel','error','-nostdin']
    subprocess.run(cmd+['-f','lavfi','-i','testsrc2=size=320x180:rate=30',
                        '-frames:v','30','-c:v','libvpx-vp9','-threads','2','-speed','6',
                        '-pix_fmt','yuv420p','-f','ivf',clip],check=True,timeout=25)
    subprocess.run(cmd+['-c:v','libvpx-vp9','-i',clip,'-threads','1','-pix_fmt','nv12',
                        '-f','rawvideo',pixels],check=True,timeout=25)
    for threads in (1,2,3):
        subprocess.run([vp9,build,host,good,clip,pixels],check=True,timeout=15,
                       env={**os.environ,'BR_TEST_THREADS':str(threads)})

    rgb=Path(tmp)/'rgb'
    subprocess.run(['cc','-std=gnu11','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie',
                    '-Isrc','tests/direct_movie_rgb.c','-o',rgb],cwd=repo,check=True)
    subprocess.run([rgb],check=True,timeout=15)
    print('PASS VP9 texture color, strides and tail widths')
