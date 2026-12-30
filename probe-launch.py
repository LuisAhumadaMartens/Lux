import plistlib,os,subprocess,sys,time,tempfile,uuid
from pathlib import Path
program=sys.argv[1:]
domain=f'gui/{os.getuid()}'
label='cat.lux.playback-probe.'+uuid.uuid4().hex
with tempfile.TemporaryDirectory() as t:
 p=Path(t);pl=p/'worker.plist';out=p/'output';result=p/'exit'
 pl.write_bytes(plistlib.dumps({'Label':label,'ProgramArguments':['/bin/sh','-c','result=$1; shift; "$@"; echo $? > "$result"','playback-probe',str(result),*program],'EnvironmentVariables':{key:os.environ[key] for key in ('PATH','DEVELOPER_DIR','RUNNER_TEMP','LUX_ASSET_OFFLINE','LUX_TEST_NATIVE_WINDOWS') if key in os.environ},'ProcessType':'Interactive','StandardOutPath':str(out),'StandardErrorPath':str(out),'WorkingDirectory':str(Path.cwd()),'RunAtLoad':True}))
 subprocess.run(['launchctl','bootstrap',domain,str(pl)],check=True)
 try:
  deadline=time.monotonic()+900
  while not result.is_file():
   if time.monotonic()>deadline:raise TimeoutError(label)
   time.sleep(.2)
  print(out.read_text(),end='');sys.exit(int(result.read_text()))
 finally:subprocess.run(['launchctl','bootout',domain+'/'+label],check=True)
