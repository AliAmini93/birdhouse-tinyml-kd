// Run the logic of the two published PowerShell lines against an offline port,
// device and clock. Only the PowerShell syntax used by these lines is
// translated. Native Windows parsing, driver behaviour and real elapsed time
// remain owner observations.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const test = require('node:test');

const doc = fs.readFileSync(path.join(__dirname,
    '../../../docs/research/birdhouse_v1_boot_first_20261207/NEXT_OWNER_TEST.md'), 'utf8');
const commands = doc.match(/(?<=```powershell\n)[^\n]+/g);
assert.equal(commands.length, 2);
const [identityLine, captureLine] = commands;

const rules = [
    [/New-Object System\.IO\.Ports\.SerialPort -ArgumentList @\(\$com,921600,'None',8,'One'\)/g, 'port'],
    [/\$f=Join-Path \$env:USERPROFILE \('birdhouse_(identity|capture)_\{0\}\.bin' -f \(Get-Date -Format 'yyyyMMdd_HHmmss'\)\)/g,
        "$$f='$1.bin'"],
    [/\(Split-Path \$f -Leaf\)/g, '$$f'],
    [/\[IO\.File\]::WriteAllBytes\(\$f,\$raw\)/g, 'save($$f,$$raw)'],
    [/\[Array\]::Copy\(\$b,\$raw,\$used\)/g, '$$raw.set($$b.subarray(0,$$used))'],
    [/\[byte\[\]\]\(([^)]*)\)/g, 'Uint8Array.of($1)'],
    [/New-Object byte\[\] (\$?\w+)/g, 'new Uint8Array($1)'],
    [/\[Diagnostics\.Stopwatch\]::StartNew\(\)/g, 'clock'],
    [/\[Math\]::Min/g, 'Math.min'],
    [/\[Text\.Encoding\]::ASCII/g, 'ascii'],
    [/\(\[BitConverter\]::ToString\(\$b,0,\$used\)\)/g, 'hex($$b,$$used)'],
    [/\$_\.Exception\.GetType\(\)\.Name/g, "'Error'"],
    [/Start-Sleep -Milliseconds (\d+)/g, 'sleep($1)'],
    [/\$need=@\(/g, '$$need=['],
    [/proto=bf1'\); \$miss=/g, "proto=bf1']; $$miss="],
    [/@\(\$need \| Where-Object \{ -not \$t\.Contains\("\$_`r`n"\) \}\)/g,
        '$$need.filter($$_ => !$$t.includes($$_ + "\\r\\n"))'],
    [/\$miss\+=('[^']*')/g, '$$miss.push($1)'],
    [/\$miss \| ForEach-Object \{ Write-Output "MISSING \$_" \}/g,
        '$$miss.forEach($$_ => { Write-Output ("MISSING " + $$_) })'],
    [/\$miss\.Count/g, '$$miss.length'],
    [/"OPEN \$com"/g, '"OPEN " + $$com'],
    [/"BIRDHOUSE BOOT build=\$id n=/g, '"BIRDHOUSE BOOT build=" + $$id + " n='],
    [/"BIRDHOUSE INFO build=\$id profile=/g, '"BIRDHOUSE INFO build=" + $$id + " profile='],
    [/`r`n/g, '\\r\\n'],
    [/`r/g, '\\r'],
    // The operand may be the concatenation produced by the interpolation rules.
    [/\$t -cmatch ("[^"]*"(?: \+ \$\w+ \+ "[^"]*")?)/g, 'new RegExp($1).test($$t)'],
    [/\belseif\b/g, 'else if'],
    [/\.Contains\(/g, '.includes('],
    [/\.Trim\(\)/g, '.trim()'],
    [/\$q\.Length/g, '$$q.length'],
    [/ -lt /g, ' < '], [/ -le /g, ' <= '], [/ -ge /g, ' >= '], [/ -gt /g, ' > '],
    [/ -eq /g, ' === '], [/ -ne /g, ' !== '], [/ -and /g, ' && '], [/ -or /g, ' || '], [/-not /g, '!'],
    [/\$true/g, 'true'], [/\$false/g, 'false'],
];
const used = new Set();

// ("..{0}.." -f a,b)  ->  fmt("..{0}..",a,b)
function formats(source) {
    return source.replace(/\(("[^"]*"|'[^']*') -f ((?:[^()]|\((?:[^()]|\([^()]*\))*\))*)\)/g, 'fmt($1,$2)');
}

// Write-Output X  ->  print(X), where X ends at ';' or ' }' outside brackets and quotes.
function outputs(source) {
    let result = '', from = 0;
    for (;;) {
        const at = source.indexOf('Write-Output ', from);
        if (at < 0) return result + source.slice(from);
        let end = at + 'Write-Output '.length, depth = 0, quote = null;
        for (; end < source.length; end++) {
            const c = source[end];
            if (quote) { if (c === quote) quote = null; continue; }
            if (c === '"' || c === "'") quote = c;
            else if (c === '(') depth++;
            else if (c === ')') depth--;
            else if (depth === 0 && (c === ';' || (c === ' ' && source[end + 1] === '}'))) break;
        }
        result += source.slice(from, at) + 'print(' + source.slice(at + 'Write-Output '.length, end) + ')';
        from = end;
    }
}

function translate(line) {
    assert.ok(line.startsWith('& { ') && line.endsWith(' }'));
    let body = line.slice(4, -2);
    rules.forEach(([pattern, replacement], index) => {
        const next = body.replace(pattern, replacement);
        if (next !== body) used.add(index);
        body = next;
    });
    return outputs(formats(body));
}

const bodies = {identity: translate(identityLine), capture: translate(captureLine)};
const ID = identityLine.match(/\$id='([^']+)'/)[1];
const need = [...identityLine.match(/\$need=@\((.*?)\); \$miss=/)[1].matchAll(/'([^']*)'/g)].map(m => m[1]);
const crlf = lines => lines.map(l => l + '\r\n').join('');
const platform = 'BIRDHOUSE INFO platform=himax-boot-first stack_size=8188 stack_painted=1 stack_peak=900 heap_size=201712';
const infoBlock = (change = l => l) => crlf([...need.slice(0, 6), platform, ...need.slice(6)].map(change));
const marker = n => `BIRDHOUSE BOOT build=${ID} n=${n} pdm=NEVER_INITIALIZED\r\n`;

// `device(command, now, emit)` is called for each host write; `idle(now, emit)`
// on each poll.
function run(which, {device = () => {}, idle = () => {}, openFails = false} = {}) {
    const clock = {ElapsedMilliseconds: 0};
    const log = [], writes = [], saved = {};
    let pending = Buffer.alloc(0), opens = 0, closes = 0, queue = [];
    const emit = (text, delay = 0) => queue.push({at: clock.ElapsedMilliseconds + delay, bytes: Buffer.from(text, 'latin1')});
    const deliver = () => {
        const due = queue.filter(q => q.at <= clock.ElapsedMilliseconds);
        queue = queue.filter(q => q.at > clock.ElapsedMilliseconds);
        pending = Buffer.concat([pending, ...due.map(q => q.bytes)]);
    };
    const port = {
        Open() {
            opens++;
            assert.deepEqual([this.Handshake, this.DtrEnable, this.RtsEnable, this.DiscardNull,
                this.ParityReplace, this.ReadTimeout, this.WriteTimeout], ['None', true, false, false, 0, 200, 1000]);
            if (openFails) throw Error();
        },
        get BytesToRead() { idle(clock.ElapsedMilliseconds, emit); deliver(); return pending.length; },
        Read(buffer, offset, n) {
            assert.ok(n > 0 && n <= buffer.length - offset);
            const size = Math.min(n, 97);  // lines arrive split across reads
            buffer.set(pending.subarray(0, size), offset);
            pending = pending.subarray(size);
            return size;
        },
        Write(bytes, offset, n) {
            assert.deepEqual([offset, n], [0, bytes.length]);
            const text = Buffer.from(bytes).toString('latin1');
            writes.push({text, at: clock.ElapsedMilliseconds});
            device(text, clock.ElapsedMilliseconds, emit);
        },
        Dispose() { closes++; }
    };
    const ascii = {
        GetString: (b, i, n) => Buffer.from(b.subarray(i, i + n)).toString('latin1'),
        GetBytes: s => new Uint8Array(Buffer.from(s, 'latin1')),
    };
    const context = {port, clock, ascii,
        print: s => log.push(String(s)),
        fmt: (f, ...a) => f.replace(/\{(\d)\}/g, (_, i) => String(a[i])),
        hex: (b, n) => 'HEX ' + n,
        save: (name, raw) => { saved[name] = Buffer.from(raw); },
        sleep: n => { clock.ElapsedMilliseconds += n; }};
    vm.runInNewContext(bodies[which], context, {timeout: 5000});
    assert.deepEqual([opens, closes], [1, 1]);
    return {log, writes, sent: writes.map(w => w.text), saved, elapsed: clock.ElapsedMilliseconds,
        verdict: log.find(l => /^(IDENTITY_|OUTCOME=)/.test(l))};
}

function booting() {
    let next = 0, n = 0, heard = false;
    return {
        idle: (now, emit) => { if (!heard && now >= next) { emit(marker(++n)); next = now + 2000; } },
        hear: () => { heard = true; },
    };
}

function identityDevice(reply) {
    const boot = booting();
    return {idle: boot.idle, device: (command, now, emit) => { boot.hear(); emit(reply, 20); }};
}

test('identity: one exact 13-byte command after the boot line, then match', () => {
    const r = run('identity', identityDevice(infoBlock()));
    assert.deepEqual(r.sent, ['AT+BIRDINFO?\r']);
    assert.equal(Buffer.from(r.sent[0]).toString('hex'), '41542b42495244494e464f3f0d');
    assert.equal(r.verdict, 'IDENTITY_MATCH');
    assert.ok(r.log.includes('SENT=1 RX_BYTES=' + r.saved['identity.bin'].length));
    assert.ok(r.elapsed < 8000);
});

test('identity: silence, another build or the old probe get no bytes', () => {
    const other = marker(1).replace(ID, 'BHF1-0000000000000000');
    for (const text of ['', other, 'BHBOOT-261205\r\n', marker(1).slice(0, -2)]) {
        const r = run('identity', {idle: (now, emit) => { if (now === 0) emit(text); }});
        assert.deepEqual(r.sent, [], JSON.stringify(text));
        assert.equal(r.verdict, 'IDENTITY_NOT_CONFIRMED');
        assert.ok(r.log.includes('NO_EXPECTED_BOOT_LINE nothing_sent'));
        assert.ok(r.elapsed >= 8000 && r.elapsed < 8100);
    }
});

test('identity: any changed or missing field is not a match', () => {
    const changes = [
        [/NEVER_INITIALIZED pdm_open_calls=0/, 'READY pdm_open_calls=1'],
        [/armed=0/, 'armed=1'], [/rx_lost=0/, 'rx_lost=1'], [/9e04d177/, '9e04d178'],
        [/model_crc=7ae54f96/, 'model_crc=00000000'], [/nodes=15/, 'nodes=14'],
        [/threshold=0\.673462986946106/, 'threshold=0.5'], [/platform=himax-boot-first/, 'platform=other'],
        [/END proto=bf1/, 'EN'],
    ];
    for (const [from, to] of changes) {
        const reply = infoBlock(l => l.replace(from, to));
        assert.notEqual(reply, infoBlock(), String(from));
        const r = run('identity', identityDevice(reply));
        assert.equal(r.verdict, 'IDENTITY_NOT_CONFIRMED', String(from));
        assert.equal(r.sent.length, 1);
        assert.ok(r.log.some(l => l.startsWith('MISSING ')));
    }
});

test('identity: no reply ends at the deadline without a second command', () => {
    const r = run('identity', identityDevice(''));
    assert.equal(r.sent.length, 1);
    assert.equal(r.verdict, 'IDENTITY_NOT_CONFIRMED');
    assert.ok(r.elapsed >= 15000 && r.elapsed < 15100);
});

test('identity: failed open and flood both end bounded', () => {
    const failed = run('identity', {openFails: true});
    assert.deepEqual([failed.sent, failed.verdict], [[], 'IDENTITY_NOT_CONFIRMED']);
    const flood = run('identity', {idle: (now, emit) => emit('x'.repeat(4000))});
    assert.deepEqual(flood.sent, []);
    assert.equal(flood.saved['identity.bin'].length, 8192);
});

const result = (state = 'DONE') => crlf([
    `BIRDHOUSE RESULT seq=1 source=MIC state=${state} decision=NONE`,
    'BIRDHOUSE COMPUTE seq=1 feature_crc=00000000 capture_us=1 preprocess_us=1 invoke_us=1 arena_used=1']);

function captureDevice({info = infoBlock(), arm = 'arm_rc=0', run: onRun, dma = 'BIRDHOUSE DMA armed=1\r\n'} = {}) {
    return {device: (command, now, emit) => {
        if (command === 'AT+BIRDINFO?\r') emit(info, 20);
        else if (command === 'AT+BIRDDMA=1\r') emit(`BIRDHOUSE DMA ${arm} capture_queued=0\r\n`, 20);
        else if (command === 'AT+BIRDRUN=1\r') (onRun || (e => {
            e('BIRDHOUSE RUN queued=1 rc=0\r\n', 20);
            e(result(), 6000);
        }))(emit);
        else if (command === 'AT+BIRDDMA?\r') emit(dma, 20);
        else assert.fail('unexpected command ' + JSON.stringify(command));
    }};
}
const ARM = ['AT+BIRDINFO?\r', 'AT+BIRDDMA=1\r', 'AT+BIRDRUN=1\r'];

test('capture: four commands in order, nothing sent while the run is open', () => {
    const r = run('capture', captureDevice());
    assert.deepEqual(r.sent, [...ARM, 'AT+BIRDDMA?\r']);
    assert.ok(r.writes[3].at - r.writes[2].at >= 6000);
    assert.match(r.verdict, /^OUTCOME=RESULT_RECEIVED COMMANDS_SENT=4 /);
    assert.ok(r.saved['capture.bin'].includes('BIRDHOUSE COMPUTE seq=1'));
});

test('capture: a failed result is followed by the one diagnostic query only', () => {
    const r = run('capture', captureDevice({run: e => e(result('FAILED'), 8000)}));
    assert.deepEqual(r.sent, [...ARM, 'AT+BIRDDMA?\r']);
});

test('capture: wrong state or build stops before arming', () => {
    for (const change of [[/armed=0/, 'armed=1'], [/run_attempted=0/, 'run_attempted=1'], [new RegExp(ID.replace(/[$@]/g, '\\$&')), 'BHF1-0']]) {
        const r = run('capture', captureDevice({info: infoBlock(l => l.replace(...change))}));
        assert.deepEqual(r.sent, ARM.slice(0, 1), String(change));
        assert.match(r.verdict, /^OUTCOME=STOP_IDENTITY_OR_STATE /);
    }
    const quiet = run('capture', captureDevice({info: ''}));
    assert.deepEqual(quiet.sent, ARM.slice(0, 1));
    assert.match(quiet.verdict, /^OUTCOME=STOP_NO_IDENTITY /);
});

test('capture: refused arm never runs', () => {
    for (const arm of ['arm_rc=-1', 'arm_rc=-3', 'arm_rc=']) {
        const r = run('capture', captureDevice({arm}));
        assert.deepEqual(r.sent, ARM.slice(0, 2), arm);
        assert.match(r.verdict, /^OUTCOME=STOP_NOT_ARMED /);
    }
});

test('capture: refusal and silence end without any further command', () => {
    const refused = run('capture', captureDevice({run: e =>
        e('BIRDHOUSE RUN queued=0 rc=-5\r\nBIRDHOUSE GATE refused=pdm_init\r\n', 20)}));
    assert.deepEqual(refused.sent, ARM);
    assert.match(refused.verdict, /^OUTCOME=STOP_RUN_REFUSED /);
    const silent = run('capture', captureDevice({run: e => e('BIRDHOUSE RUN queued=1 rc=0\r\n', 20)}));
    assert.deepEqual(silent.sent, ARM);
    assert.match(silent.verdict, /^OUTCOME=NO_RESULT_IN_30S /);
    assert.ok(silent.elapsed - silent.writes[2].at >= 30000);
});

test('every translation rule applied to a published line', () => {
    assert.deepEqual(rules.map((_, i) => i).filter(i => !used.has(i)), []);
});
