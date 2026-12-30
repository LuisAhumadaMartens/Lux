set -u
echo "::group::processes"
pgrep -af 'release-browser/firefox/' | cut -c1-260
echo "::endgroup::"
echo "::group::threads by cpu"
ps -eLo pid,tid,pcpu,stat,wchan:40,comm --sort=-pcpu | head -40
echo "::endgroup::"
sleep 3
for pid in $(pgrep -f 'release-browser/firefox/.*-contentproc.* tab$|release-browser/firefox/.* -contentproc .*tab') $(pgrep -f 'release-browser/firefox/firefox.*--marionette'); do
  echo "::group::stacks of $pid $(cat /proc/$pid/comm)"
  top -H -b -n 1 -p "$pid" | head -30
  sudo cat "/proc/$pid/maps" > "/tmp/maps-$pid"
  sudo gdb -p "$pid" -batch -ex 'set pagination off' -ex 'info threads' -ex 'thread apply all bt 40' > "/tmp/bt-$pid" 2>&1
  python3 tools/probe/symbolicate.py "/tmp/maps-$pid" "/tmp/bt-$pid"
  echo "::endgroup::"
done
