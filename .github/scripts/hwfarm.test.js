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
const { classify, summarize, refusal } = require('./hwfarm.js');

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
// every submitted test comes back with `verdict`.
function runNamed(verdict, names) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'hwfarm-test-'));
    const log = path.join(root, 'submitted');
    const bin = path.join(root, 'bin');
    fs.mkdirSync(bin);
    fs.writeFileSync(path.join(bin, 'npx'), `#!${process.execPath}
const args = process.argv.slice(2);
const has = (a) => args.includes(a);
if (has('submit')) {
    require('node:fs').appendFileSync(${JSON.stringify(log)}, args[args.indexOf('--exe') + 1] + '\\n');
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
                                env: { ...process.env, PATH: `${bin}${path.delimiter}${process.env.PATH}` } });
    } catch (e) {
        status = e.status;
        output = `${e.stdout}${e.stderr}`;
    }
    const submitted = fs.existsSync(log) ? fs.readFileSync(log, 'utf8').trim().split('\n') : [];
    fs.rmSync(root, { recursive: true, force: true });
    return { status, output, submitted };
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
