import bisect
import gzip
import os
import re
import subprocess
import sys
import urllib.request


def debug_id(path):
    notes = subprocess.run(["readelf", "-n", path], capture_output=True, text=True).stdout
    found = re.search(r"Build ID: ([0-9a-f]+)", notes)
    if not found:
        return None
    raw = bytes.fromhex(found.group(1)[:32].ljust(32, "0"))
    swapped = raw[0:4][::-1] + raw[4:6][::-1] + raw[6:8][::-1] + raw[8:]
    return swapped.hex().upper() + "0"


def symbols(path):
    name = os.path.basename(path)
    identifier = debug_id(path)
    if identifier is None:
        return None
    url = f"https://symbols.mozilla.org/{name}/{identifier}/{name}.sym"
    cache = f"/tmp/{name}.{identifier}.sym"
    if not os.path.exists(cache):
        try:
            with urllib.request.urlopen(url, timeout=120) as response:
                data = response.read()
        except Exception as error:
            print(f"no symbols for {name}: {error}")
            open(cache, "w").close()
            return None
        if data[:2] == b"\x1f\x8b":
            data = gzip.decompress(data)
        with open(cache, "wb") as output:
            output.write(data)
    table = []
    with open(cache, errors="replace") as source:
        for line in source:
            fields = line.split()
            if not fields:
                continue
            if fields[0] == "FUNC":
                start = 2 if fields[1] == "m" else 1
                table.append((int(fields[start], 16), " ".join(fields[start + 3:])))
            elif fields[0] == "PUBLIC":
                start = 2 if fields[1] == "m" else 1
                table.append((int(fields[start], 16), " ".join(fields[start + 2:])))
    table.sort()
    return table


def main():
    maps, trace = sys.argv[1], sys.argv[2]
    ranges = []
    bases = {}
    with open(maps) as source:
        for line in source:
            fields = line.split()
            if len(fields) < 6 or not fields[5].startswith("/"):
                continue
            start, end = (int(part, 16) for part in fields[0].split("-"))
            bases.setdefault(fields[5], start - int(fields[2], 16))
            ranges.append((start, end, fields[5]))
    tables = {}
    with open(trace) as source:
        for line in source:
            line = line.rstrip()
            found = re.match(r"(#\d+\s+)(0x[0-9a-f]+)", line)
            if found:
                address = int(found.group(2), 16)
                for start, end, path in ranges:
                    if start <= address < end and "release-browser" in path:
                        if path not in tables:
                            tables[path] = symbols(path)
                        table = tables[path]
                        if table:
                            offset = address - bases[path]
                            index = bisect.bisect_right(table, (offset, "\U0010ffff")) - 1
                            if index >= 0:
                                line = f"{found.group(1)}{table[index][1][:220]} +{offset - table[index][0]:#x} [{os.path.basename(path)}]"
                        break
            print(line[:300])


main()
