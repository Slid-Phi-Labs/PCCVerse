"""Cross-check trustream.py vs the C port: identical streams + cross-decoding."""
import os, random, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.environ.get("TRUSTREAM_PY_DIR", os.path.join(HERE, "../../trustream")))
import trustream
C = os.path.join(HERE, "trustream"); D = tempfile.mkdtemp()
def run(mode, data):
    open(D+"/in","wb").write(data); subprocess.run([C, mode, D+"/in", D+"/out"], check=True); return open(D+"/out","rb").read()
random.seed(4)
cases = {"empty": b"", "one_zero": b"\0", "one": b"x", "zeros": bytes(16384), "ramp": bytes(range(256))*16,
         "down": bytes((200 - 3*i) % 256 for i in range(9000)), "flat": b"A"*5000, "text": open(trustream.__file__,"rb").read(),
         "mix": bytes(16384) + bytes(range(256))*16 + b"error: disk full\n"*200, "rand": bytes(random.randrange(256) for _ in range(20000)),
         "odd_tail": bytes(4097), "two_bytes": b"\x05\x07"}
for t in range(40):
    parts = []
    for _ in range(random.randint(1, 6)):
        k = random.choice(["z", "r", "s"]); L = random.choice([1, 2, 3, 100, 4095, 4096, 4097, 9000])
        parts.append(bytes(L) if k == "z" else bytes((random.randrange(256) + random.randrange(-3, 4)*i) % 256 for i in range(L)) if k == "r" else bytes(random.randrange(256) for _ in range(L)))
    cases["fuzz%d" % t] = b"".join(parts)
ok = 0; fails = []
for name, data in cases.items():
    py = trustream.encode_stream(data); c = run("c", data)
    good = py == c and run("d", py) == data and trustream.decode_stream(c) == data
    ok += good
    if not good: fails.append(name)
print("%d/%d identical streams + cross-decode OK" % (ok, len(cases)))
for f in fails: print("FAIL", f)
sys.exit(1 if fails else 0)
