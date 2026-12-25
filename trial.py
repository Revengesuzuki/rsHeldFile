"""Runs other projects' tests plain and with new files held open, then prints an encrypted summary."""
import collections, gzip, json, os, re, shutil, subprocess, sys, time

ev = json.load(open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8"))["inputs"]
KEY, HERE, ROOT = ev["key"], os.getcwd(), "D:\\p"
os.makedirs(ROOT, exist_ok=True)
ERR = re.compile(r"^panic:|Access is denied|being used by another|EPERM|EBUSY|EACCES|ENOTEMPTY|WinError \d+|not empty|cannot create a file when", re.I)
out = []

def sh(cmd, cwd, env=None, t=300):
    try:
        r = subprocess.run(cmd, cwd=cwd, env=env, shell=isinstance(cmd, str), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=t)
        return r.returncode, r.stdout.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        return None, (e.stdout or b"").decode("utf-8", "replace")

def results(kind, text):
    if kind == "go":
        return {m[2]: m[1] for m in re.finditer(r"--- (PASS|FAIL|SKIP): (\S+)", text)}
    if kind == "py":
        return {m[2]: {"PASSED": "PASS", "FAILED": "FAIL", "ERROR": "FAIL"}[m[1]] for m in re.finditer(r"^(PASSED|FAILED|ERROR) (\S+)", text, re.M)}
    return {m[2].strip(): "FAIL" if m[1] else "PASS" for m in re.finditer(r"^\s*(not )?ok \d+ (?:- )?(.+?)(?: # .*)?$", text, re.M)}

def trial(n, line):
    # kind | repo | folder | setup | command
    kind, repo, sub, setup, cmd = [x.strip() for x in line.split("|")]
    src = f"{ROOT}\\{n}"
    name, _, rev = repo.partition("@")
    c, t = sh(["git", "clone", "-q", *([] if rev else ["--depth", "1"]), "https://github.com/" + name, src], ROOT)
    if not c and rev: c, t = sh(["git", "checkout", "-q", rev], src)
    if c: return [f"{repo}: clone failed {t[-200:]}"]
    cwd = os.path.join(src, sub)
    if setup:
        c, t = sh(setup, cwd, t=240)
        if c != 0: return [f"{repo}: setup failed {t[-500:]}"]
    rows, tmp = [], f"{ROOT}\\t{n}"
    def once(mode):
        shutil.rmtree(tmp, ignore_errors=True); os.makedirs(tmp, exist_ok=True)
        fl = {"plain": ["--off"], "polite": ["--share-delete", "--renamed"], "strict": ["--renamed"]}[mode]
        env = dict(os.environ, TEMP=tmp, TMP=tmp, CI="1")
        t0 = time.time()
        c, text = sh([HERE + "\\holder.exe", *fl, "--hold", "200", "--log", f"{ROOT}\\h.log", "--dir", tmp, "--dir", cwd, "--", "cmd", "/c", cmd], cwd, env, 150)
        info = (re.findall(r"\[holder\].*", text) or ["TIMEOUT"])[-1]
        return c, results(kind, text), text, f"{info} {time.time() - t0:.0f}s"
    base = [once("plain") for _ in range(2)]
    ok = {t for t, v in base[0][1].items() if v == "PASS" and base[1][1].get(t) == "PASS"}
    rows.append(f"## {repo}/{sub}: stable {len(ok)} basefail {sum(v == 'FAIL' for v in base[0][1].values())} exit {base[0][0]} {base[0][3]}")
    if not ok: return rows + [base[0][2][-600:]]
    for mode in "polite", "strict":
        cnt, lines, infos, lost = collections.Counter(), collections.Counter(), [], collections.Counter()
        for _ in range(2):
            c, st, text, info = once(mode); infos.append(info)
            for t in ok:
                if st.get(t) == "FAIL": cnt[t] += 1
                elif t not in st: lost[t] += 1
            for l in text.splitlines():
                if ERR.search(l): lines[re.sub(r"\d{3,}", "#", l.strip())[:230]] += 1
        rows.append(f" {mode}: fail2={sorted(t for t in cnt if cnt[t] == 2)[:14]} n2={sum(v == 2 for v in cnt.values())} n1={sum(v == 1 for v in cnt.values())} lost={len(lost)} | {infos}")
        rows += [f"   {k}x {l}" for l, k in lines.most_common(5)]
    return rows

for n, line in enumerate(l for l in ev["targets"].split(";") if l.strip()):
    t0 = time.time()
    try: out += trial(n, line)
    except Exception as e: out.append(f"target {n}: {e!r}")
    print(f"target {n} done in {time.time() - t0:.0f}s", flush=True)
open("out.gz", "wb").write(gzip.compress("\n".join(out).encode()))
subprocess.run(["openssl", "enc", "-aes-256-cbc", "-pbkdf2", "-a", "-A", "-in", "out.gz", "-out", "out.enc", "-pass", "stdin"], input=KEY.encode(), check=True)
blob = open("out.enc").read()
with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
    f.write("```\n" + "\n".join(blob[i:i + 900] for i in range(0, len(blob), 900)) + "\n```\n")
