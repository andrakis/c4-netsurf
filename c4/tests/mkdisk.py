# mkdisk.py FROM TO [--prog FILE] [--res DIR NAME...] FILE...: TO is FROM's C4IX
# disk, file by file as links (refreshed if it is there already), with a
# directory /nstest holding each FILE under its own name (test-netsurf's
# pages and their pictures); with --prog, FILE as /nstest/netsurf, and with
# --res, DIR's files NAME... in /nstest/res: a NetSurf the disk has not got
# (test-netsurf's NS_PROG)
import os, re, sys
args = sys.argv[1:]
src, dst = args[0], args[1]
args = args[2:]
prog, res = None, []
if args[:1] == ['--prog']:
    prog, args = args[1], args[2:]
if args[:1] == ['--res']:
    rdir, args = args[1], args[2:]
    while args and args[0] != '--':
        res.append(os.path.join(rdir, args[0])); args = args[1:]
    args = args[1:]
files = args

def put(path, data):                    # a new file in the old one's place: never through a link
    with open(path + '.new', 'wb') as f:
        f.write(data)
    os.replace(path + '.new', path)

for d, _, names in os.walk(src):
    t = os.path.join(dst, os.path.relpath(d, src))
    os.makedirs(t, exist_ok=True)
    for f in names:
        a, b = os.path.join(d, f), os.path.join(t, f)
        if os.path.exists(b) and os.path.samefile(a, b):
            continue
        os.link(a, b + '.new')
        os.replace(b + '.new', b)

block, sizes = '\tnstest/:\n', ''
def add(path, name, disk, indent):
    global block, sizes
    data = open(path, 'rb').read()
    put(dst + '/' + disk, data)
    block += '\t' * indent + '%s: %s\n' % (name, disk)
    sizes += '%d %s\n' % (len(data), disk)
for f in files:
    add(f, os.path.basename(f), 'x-nstest-' + os.path.basename(f), 2)
if prog:
    add(prog, 'netsurf', 'x-nstest-netsurf.c4r', 2)
if res:
    block += '\t\tres/:\n'
    for f in res:
        add(f, os.path.basename(f), 'x-nstest-res-' + os.path.basename(f), 3)
m = open(src + '/c4ix.vfs.txt').read()
if not re.search(r'(?m)^/: root\n', m):
    sys.exit('mkdisk: no "/: root" in the manifest')
put(dst + '/c4ix.vfs.txt', re.sub(r'(?m)^/: root\n', lambda k: k[0] + block, m, count=1).encode())
z = open(src + '/c4ix.sizes').read()
put(dst + '/c4ix.sizes', (z + sizes).encode())
