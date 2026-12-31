# At which hold time does each way of trying again fail? 6 runs for each time.
import collections, os, re, subprocess, sys
tool, retry = map(os.path.abspath, sys.argv[1:3]); os.makedirs('empty', exist_ok=True)
names = ['fixed', 'doubling', 'random', 'deadline']
for arg in ([], ['together']):
    res = {n: [] for n in names}; bad = 0
    for hold in range(140, 420, 20):
        n = collections.Counter()
        for r in range(6):
            subprocess.run([tool, 'run', '--runs', '1', '--holder', 'strict', '--hold', str(hold), '--dir', 'empty', '--keep', 'keep', '--', retry, *arg], capture_output=True)
            t = open('keep/2-strict-output.txt').read(); held = len(open('keep/2-strict-held.txt').readlines())
            bad += held < 4
            for x in names: n[x] += bool(re.search(r'^ok \d+ - ' + x, t, re.M))
        for x in names: res[x].append(f'{hold}:{n[x]}')
    print('at the same time' if arg else 'one after the other', '- runs with a file that was not held:', bad)
    for x in names: print(' ', x.ljust(9), ' '.join(res[x]), flush=True)
