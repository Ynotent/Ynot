"""A stand-in for the ACE-Step API server, for testing Ynot AI Studio without the model.
Same endpoints and reply shapes; the "music" is a few seconds of tones."""
import json, math, os, struct, sys, threading, urllib.parse, uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1])
OUT = sys.argv[2]
os.makedirs(OUT, exist_ok=True)
tasks = {}
log = open(os.path.join(OUT, "requests.jsonl"), "a")

def wav16(path, seconds, freqs, rate=48000, amp=0.25):
    n = int(seconds * rate)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + n * 4) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, rate, rate * 4, 4, 16))
        f.write(b"data" + struct.pack("<I", n * 4))
        buf = bytearray()
        for i in range(n):
            t = i / rate
            v = sum(math.sin(2 * math.pi * fr * t) for fr in freqs) * amp / max(1, len(freqs)) if freqs else 0.0
            s = int(max(-1, min(1, v)) * 32767)
            buf += struct.pack("<hh", s, s)
        f.write(buf)

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def reply(self, obj, code=200):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)
    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        if u.path == "/health":
            return self.reply({"data": {"status": "ok", "service": "ACE-Step API"}, "code": 200})
        if u.path == "/v1/audio":
            p = urllib.parse.parse_qs(u.query)["path"][0]
            data = open(p, "rb").read()
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        self.reply({"error": "not found"}, 404)
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
        u = urllib.parse.urlparse(self.path)
        if u.path == "/v1/init":
            log.write(json.dumps({"init": body}) + "\n"); log.flush()
            return self.reply({"data": {"message": "ok", "loaded_model": body.get("model")}, "code": 200})
        if u.path == "/release_task":
            # Like the real engine: audio paths must be in the system temp folder.
            tmp = os.path.realpath(__import__("tempfile").gettempdir())
            for key in ("src_audio_path", "reference_audio_path"):
                p = body.get(key)
                if p and os.path.isabs(p) and os.path.commonpath([tmp, os.path.realpath(p)]) != tmp:
                    return self.reply({"detail": "absolute audio file paths are not allowed"}, 400)
            src = body.get("src_audio_path")
            body["_src_existed"] = bool(src and os.path.exists(src))
            log.write(json.dumps(body) + "\n"); log.flush()
            tid = str(uuid.uuid4())
            files = []
            instr = body.get("instruction", "")
            silent = any(w in instr for w in ("brass", "woodwinds"))
            for k in range(int(body.get("batch_size", 1))):
                p = os.path.join(OUT, tid + "-%d.wav" % k)
                wav16(p, 3.0, [] if silent else [220 * (k + 1), 330, 440])
                files.append(p)
            fail = os.environ.get("FAKE_FAIL_THINKING") == "1" and (body.get("thinking") or body.get("sample_mode"))
            tasks[tid] = {"polls": 0, "files": files, "fail": bool(fail)}
            return self.reply({"data": {"task_id": tid, "status": "queued", "queue_position": 1}, "code": 200})
        if u.path == "/query_result":
            out = []
            for tid in body.get("task_id_list", []):
                t = tasks.get(tid)
                if not t: continue
                t["polls"] += 1
                if t["polls"] < 2:
                    out.append({"task_id": tid, "status": 0, "result": ""})
                elif t["fail"]:
                    out.append({"task_id": tid, "status": 2, "result": json.dumps([{"file": "", "status": 2, "error": "LLM backend vllm is not available"}])})
                else:
                    res = [{"file": "/v1/audio?path=" + urllib.parse.quote(f, safe=""), "status": 1,
                            "metas": {"bpm": 120, "keyscale": "A minor"}} for f in t["files"]]
                    out.append({"task_id": tid, "status": 1, "result": json.dumps(res)})
            return self.reply({"data": out, "code": 200})
        self.reply({"error": "not found"}, 404)

ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
