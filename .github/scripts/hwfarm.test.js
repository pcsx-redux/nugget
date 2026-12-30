'use strict';

// node --test .github/scripts/hwfarm.test.js ; run by the rfc-script job in build.yml.
//
// The tickets and envelopes below have the shapes `hwtest status --json` and
// `hwtest result --json` return. The infra ones are what the coordinator
// writes on its own (scheduler.ts): a minimal envelope with runner "unknown"
// and the console revision copied from the request.

const test = require('node:test');
const assert = require('node:assert');
const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { classify, summarize, refusal, reportOutage } = require('./hwfarm.js');

const done = { state: 'DONE', failure: null };
const failed = (code, message = '') => ({ state: 'FAILED', failure: { code, message, retryable: true } });
const env = (verdict, warnings = [], runnerId = 'runner_906c118d') => ({
    verdict,
    warnings,
    runner: { runnerId },
    console: { consoleRevision: 'SCPH-5501' },
});
const synth = (verdict) => env(verdict, [], 'unknown');

test('exit code 0 passes', () => {
    assert.deepStrictEqual(classify(done, [env('PASS')]), { kind: 'pass', state: 'success', detail: 'pass' });
});

test('a nonzero exit code is a test failure', () => {
    const r = classify(done, [env('FAIL', [{ code: 'NONZERO_EXIT', message: 'program exited with code 1' }])]);
    assert.strictEqual(r.state, 'failure');
    assert.strictEqual(r.detail, 'program exited with code 1');
});

test('a program that never halts is a test failure', () => {
    const r = classify(failed('TIMEOUT'), [env('TIMEOUT', [{ code: 'NO_HALT', message: '' }])]);
    assert.strictEqual(r.state, 'failure');
});

test('a program that crashes is a test failure', () => {
    const r = classify(failed('ERROR'), [env('ERROR', [{ code: 'PROGRAM_STOPPED', message: 'program stopped (AdEL) at 0x80010000' }])]);
    assert.strictEqual(r.state, 'failure');
});

for (const [code, verdict] of [['heartbeat_timeout', 'RUNNER_LOST'], ['lease_timeout', 'TIMEOUT'], ['runner_lost', 'RUNNER_LOST']]) {
    test(`${code} is infrastructure, never failure`, () => {
        const r = classify(failed(code), [synth(verdict)]);
        assert.strictEqual(r.kind, 'infra');
        assert.strictEqual(r.state, 'error');
        assert.match(r.detail, new RegExp(`^${code}`));
    });
}

for (const code of ['RUNNER_LOST', 'queue_timeout', 'cancelled', 'stop_requested', 'aborted', 'ABORTED']) {
    test(`${code} is infrastructure`, () => {
        assert.strictEqual(classify(failed(code), []).state, 'error');
    });
}

test('lease_timeout stays infra even though its verdict reads TIMEOUT', () => {
    // No NO_HALT warning: the runner never reported, nothing ran to a deadline.
    assert.strictEqual(classify(failed('lease_timeout'), [synth('TIMEOUT')]).state, 'error');
    assert.strictEqual(classify(failed('TIMEOUT'), [synth('TIMEOUT')]).state, 'error');
});

test('an unread exit code is infrastructure', () => {
    assert.strictEqual(classify(failed('ERROR'), [env('ERROR', [{ code: 'EXIT_CODE_UNREAD', message: '' }])]).state, 'error');
});

test('a runner error leaves no failure and is infrastructure', () => {
    assert.strictEqual(classify({ state: 'FAILED', failure: null }, []).detail, 'runner error');
});

test('unknown codes, unreadable and non-terminal tickets are never failure', () => {
    assert.strictEqual(classify(failed('something_new'), []).state, 'error');
    assert.strictEqual(classify(undefined, []).state, 'error');
    assert.strictEqual(classify({ state: 'QUEUED' }, []).state, 'error');
    assert.strictEqual(classify(done, []).state, 'error');
});

test('the last attempt decides after a requeue', () => {
    assert.strictEqual(classify(done, [synth('RUNNER_LOST'), env('PASS')]).state, 'success');
});

test('a FAIL verdict on a FAILED ticket is a test failure, not infra', () => {
    const r = classify({ state: 'FAILED' }, [env('FAIL', [{ code: 'NONZERO_EXIT', message: 'program exited with code 1' }])]);
    assert.strictEqual(r.kind, 'test');
    assert.strictEqual(r.state, 'failure');
});

const r = (name, kind) => ({ name, kind, detail: kind === 'infra' ? 'heartbeat_timeout: runner heartbeat lost' : kind });

test('summary: all pass is success', () => {
    assert.strictEqual(summarize([r('a', 'pass'), r('b', 'pass')]).state, 'success');
});

test('summary: infra alone is error, named as infrastructure', () => {
    const s = summarize([r('a', 'pass'), r('b', 'infra')]);
    assert.strictEqual(s.state, 'error');
    assert.match(s.description, /^INFRASTRUCTURE \(1\): heartbeat_timeout x1/);
});

test('summary: infra causes are counted separately', () => {
    const s = summarize([
        { name: 'a', kind: 'infra', state: 'error', detail: 'queue_timeout: never leased' },
        { name: 'b', kind: 'infra', state: 'error', detail: 'queue_timeout: never leased' },
        { name: 'c', kind: 'infra', state: 'error', detail: 'still LEASED' },
    ]);
    assert.strictEqual(s.description, 'INFRASTRUCTURE (3): queue_timeout x2, still LEASED x1');
});

test('summary: a real failure outranks infra', () => {
    assert.strictEqual(summarize([r('a', 'test'), r('b', 'infra')]).state, 'failure');
});

test('summary: nothing submitted is error', () => {
    assert.strictEqual(summarize([]).state, 'error');
});

test('description fits a commit status', () => {
    const many = Array.from({ length: 47 }, (_, i) => r(`gpu-raster-phase${i}`, 'test'));
    assert.ok(summarize(many).description.length <= 140);
});

test('refusal: names the unlisted and the unbuilt tests', () => {
    const r = refusal([
        'UNLISTED: tests/bios/loadexe/loadexe.ps-exe is neither run nor skipped',
        'UNLISTED: tests/sio/reset/sio-reset.ps-exe is neither run nor skipped',
        'MISSING: tests/bios/kernel-printf-strcmp/kernel-printf-strcmp.ps-exe was not built',
    ]);
    assert.deepStrictEqual(r.refused, {
        unlisted: ['tests/bios/loadexe/loadexe.ps-exe', 'tests/sio/reset/sio-reset.ps-exe'],
        missing: ['tests/bios/kernel-printf-strcmp/kernel-printf-strcmp.ps-exe'],
    });
    assert.strictEqual(r.summary.state, 'error');
    assert.ok(r.summary.description.startsWith('MANIFEST REFUSED: 2 unlisted, 1 not built'));
    assert.ok(r.summary.description.length <= 140);
});

// The gate runs before anything is submitted, so this never reaches the farm:
// every listed ps-exe is missing from the scratch tree as well.
test('an unlisted ps-exe exits 2 and leaves the refusal in the results file', () => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'hwfarm-test-'));
    fs.mkdirSync(path.join(root, 'tests', 'stray'), { recursive: true });
    fs.writeFileSync(path.join(root, 'tests', 'stray', 'stray.ps-exe'), '');
    let status = 0;
    try {
        execFileSync(process.execPath, [path.join(__dirname, 'hwfarm.js'), 'run', '--out', 'out.json'],
                     { cwd: root, stdio: 'pipe', env: { ...process.env, HWTEST_TOKEN: '' } });
    } catch (e) {
        status = e.status;
    }
    assert.strictEqual(status, 2);
    const out = JSON.parse(fs.readFileSync(path.join(root, 'out.json')));
    assert.deepStrictEqual(out.refused.unlisted, ['tests/stray/stray.ps-exe']);
    assert.ok(out.summary.description.startsWith('MANIFEST REFUSED: 1 unlisted'));
    fs.rmSync(root, { recursive: true, force: true });
});

// Runs `hwfarm.js run` with a stand-in for npx, so nothing reaches the farm:
// every submitted test comes back with `verdict`. The first `failing` submits
// end with `error` on stderr instead.
function runNamed(verdict, names, failing = 0, error = '', more = {}) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'hwfarm-test-'));
    const log = path.join(root, 'submitted');
    const bin = path.join(root, 'bin');
    fs.mkdirSync(bin);
    fs.writeFileSync(path.join(bin, 'npx'), `#!${process.execPath}
const args = process.argv.slice(2);
const has = (a) => args.includes(a);
if (has('submit')) {
    const fs = require('node:fs');
    fs.appendFileSync(${JSON.stringify(log)}, args[args.indexOf('--exe') + 1] + '\\n');
    fs.appendFileSync(${JSON.stringify(log + '.keys')}, args[args.indexOf('--idempotency-key') + 1] + '\\n');
    if (fs.readFileSync(${JSON.stringify(log)}, 'utf8').split('\\n').length - 1 <= ${failing}) {
        console.error(${JSON.stringify(error)});
        process.exit(1);
    }
    console.log(JSON.stringify({ ticket: { ticketId: 'ticket_1' } }));
} else if (has('status')) {
    console.log(JSON.stringify({ state: 'DONE', failure: null }));
} else {
    console.log(JSON.stringify({ resultEnvelopes: [{ verdict: ${JSON.stringify(verdict)}, warnings: [] }] }));
}
`, { mode: 0o755 });
    let status = 0;
    let output;
    try {
        output = execFileSync(process.execPath, [path.join(__dirname, 'hwfarm.js'), 'run', '--out', 'out.json', ...names],
                              { cwd: root, stdio: 'pipe', encoding: 'utf8',
                                env: { ...process.env, HWFARM_POLL_MS: '1', ...more,
                                       PATH: `${bin}${path.delimiter}${process.env.PATH}` } });
    } catch (e) {
        status = e.status;
        output = `${e.stdout}${e.stderr}`;
    }
    const lines = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8').trim().split('\n') : []);
    const submitted = lines(log);
    const keys = lines(log + '.keys');
    fs.rmSync(root, { recursive: true, force: true });
    return { status, output, submitted, keys };
}

test('a run by name exits 0 when every test passes', () => {
    const r = runNamed('PASS', ['cpu', 'dma']);
    assert.deepStrictEqual(r.submitted, ['tests/cpu/cpu/cpu.ps-exe', 'tests/dma/dma/dma.ps-exe']);
    assert.strictEqual(r.status, 0);
});

test('a run by name exits 1 when a test fails', () => {
    const r = runNamed('FAIL', ['cpu', 'dma']);
    assert.match(r.output, /failure: 2 failed: cpu dma/);
    assert.strictEqual(r.status, 1);
});

test('an unknown name exits 2 and submits nothing', () => {
    const r = runNamed('PASS', ['cpu', 'cpuu']);
    assert.match(r.output, /cpuu/);
    assert.deepStrictEqual(r.submitted, []);
    assert.strictEqual(r.status, 2);
});

test('a submit without an answer is sent again', () => {
    for (const error of ['error: http_524: HTTP 524 <none>', 'error: fetch failed', 'error: internal_error: boom', '']) {
        const r = runNamed('PASS', ['cpu', 'dma'], 2, error);
        assert.deepStrictEqual(r.submitted, [...Array(3).fill('tests/cpu/cpu/cpu.ps-exe'), 'tests/dma/dma/dma.ps-exe']);
        assert.strictEqual(new Set(r.keys.slice(0, 3)).size, 1);
        assert.strictEqual(new Set(r.keys).size, 2);
        assert.strictEqual(r.status, 0);
    }
});

test('a refused submit is not sent again', () => {
    for (const code of ['auth_required', 'http_413']) {
        const r = runNamed('PASS', ['cpu', 'dma'], 1, `error: ${code}: no`);
        assert.deepStrictEqual(r.submitted, ['tests/cpu/cpu/cpu.ps-exe', 'tests/dma/dma/dma.ps-exe']);
        assert.ok(r.output.includes(`error: INFRASTRUCTURE (1): submit failed (${code}) x1`));
        assert.strictEqual(r.status, 1);
    }
});

test('the reason of a lost submit is in the log', () => {
    assert.match(runNamed('PASS', ['cpu'], 3, 'error: http_524: HTTP 524 <none>').output, /HTTP 524 <none>/);
});

test('no submit after its time is over', () => {
    const r = runNamed('PASS', ['cpu', 'dma', 'timers'], 1, 'error: http_524: HTTP 524 <none>', { HWFARM_SUBMIT_MS: '1' });
    assert.deepStrictEqual(r.submitted, ['tests/cpu/cpu/cpu.ps-exe']);
    assert.match(r.output, /submit failed \(http_524\) x1, not submitted x2/);
});

test('a run that is out of time still writes its results', () => {
    const r = runNamed('PASS', ['cpu', 'dma'], 0, '', { HWFARM_RUN_MS: '1' });
    assert.strictEqual(r.submitted.length, 2);
    assert.match(r.output, /INFRASTRUCTURE \(2\): out of time x2/);
});

test('a farm that is down is given up after five tests', () => {
    const names = ['cpu', 'dma', 'timers', 'gpu-irq', 'spu', 'sio-reset', 'memops-unroll'];
    const r = runNamed('PASS', names, 1000, 'error: http_502: HTTP 502 <none>');
    assert.strictEqual(r.submitted.length, 15);
    assert.match(r.output, /INFRASTRUCTURE \(7\): submit failed \(http_502\) x5, not submitted x2/);
});

// --- The issue for nights without a full result ---

const context = {
    repo: { owner: 'o', repo: 'r' }, serverUrl: 'https://github.com', runId: 9, sha: '9'.repeat(40),
};
const url = (id) => `https://github.com/o/r/actions/runs/${id}`;

// `past` has the results of the runs 8, 7, ... : a state, or null for a run
// without a status of its own.
function fakeGithub(past, issues = []) {
    const calls = [];
    const note = (name) => async (args) => { calls.push([name, args]); };
    const statuses = (ref) => {
        const id = Number(ref[0]);
        const state = past[8 - id] === 'partial' ? 'failure' : past[8 - id];
        const description = past[8 - id] === 'partial' ? partial.description : `run ${id}`;
        const pending = { context: 'hwfarm/ps1', state: 'pending', target_url: url(id) };
        const other = { context: 'hwfarm/ps1', state: 'error', target_url: url(100), description: 'of another run' };
        return state ? [{ context: 'hwfarm/ps1', state, target_url: url(id), description }, pending, other] : [other];
    };
    const github = { rest: {
        actions: { listWorkflowRuns: async () => ({ data: { workflow_runs: [
            { id: 9, head_sha: '9'.repeat(40) },
            ...past.map((_, i) => ({ id: 8 - i, head_sha: String(8 - i).repeat(40) }))] } }) },
        repos: { listCommitStatusesForRef: async ({ ref }) => ({ data: statuses(ref) }) },
        issues: { listForRepo: async () => ({ data: issues }), create: note('create'),
                  createComment: note('comment'), update: note('update') },
    } };
    return { github, calls };
}

const bad = { state: 'error', description: 'INFRASTRUCTURE (8): submit failed (http_524) x8' };
const good = { state: 'failure', description: '1 failed: cpu' };
const partial = summarize([r('cpu', 'test'), r('dma', 'infra'), r('gpu', 'infra')]);
const outage = { number: 5, title: 'hwfarm nightly: no full result' };

test('outage: one night without a result says nothing', async () => {
    const { github, calls } = fakeGithub(['success', 'error']);
    assert.strictEqual(await reportOutage({ github, context, summary: bad }), 'first night');
    assert.deepStrictEqual(calls, []);
});

test('outage: the second night opens an issue with both', async () => {
    const { github, calls } = fakeGithub(['error', 'failure', 'error']);
    assert.strictEqual(await reportOutage({ github, context, summary: bad }), 'opened');
    assert.strictEqual(calls.length, 1);
    assert.strictEqual(calls[0][0], 'create');
    assert.match(calls[0][1].body, /The last 2 runs .*runs\/9\): INFRA.*runs\/8\): run 8$/s);
});

test('outage: a failed test does not hide the tests without a result', async () => {
    assert.deepStrictEqual(partial, { state: 'failure', description: '1 failed, 2 without a result: cpu' });
    const { github, calls } = fakeGithub(['error'], [outage]);
    assert.strictEqual(await reportOutage({ github, context, summary: partial }), 'commented');
    assert.strictEqual(calls.length, 1);
    const past = fakeGithub(['partial', 'success']);
    assert.strictEqual(await reportOutage({ github: past.github, context, summary: partial }), 'opened');
});

test('outage: a run without a status of its own is passed over', async () => {
    const { github, calls } = fakeGithub([null, 'error', 'error', 'success']);
    assert.strictEqual(await reportOutage({ github, context, summary: bad }), 'opened');
    assert.match(calls[0][1].body, /The last 3 runs /);
});

test('outage: an open issue gets a comment, and is closed by a result', async () => {
    const again = fakeGithub(['error'], [{ number: 4, title: 'another' }, outage]);
    assert.strictEqual(await reportOutage({ github: again.github, context, summary: bad }), 'commented');
    assert.deepStrictEqual(again.calls.map(([name, a]) => [name, a.issue_number]), [['comment', 5]]);
    const over = fakeGithub(['error'], [outage]);
    assert.strictEqual(await reportOutage({ github: over.github, context, summary: good }), 'closed');
    assert.deepStrictEqual(over.calls.map(([name, a]) => [name, a.issue_number, a.state]), [['comment', 5, undefined], ['update', 5, 'closed']]);
});

test('outage: a result with no issue open does nothing', async () => {
    const { github, calls } = fakeGithub(['error', 'error']);
    assert.strictEqual(await reportOutage({ github, context, summary: good }), 'nothing');
    assert.deepStrictEqual(calls, []);
});
