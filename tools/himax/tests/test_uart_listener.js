// Exercise the published loop and cleanup with an offline port and clock.
// Only translate the PowerShell syntax used by this one liner. Native Windows
// parsing, driver calls and real elapsed time remain owner observations.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const test = require('node:test');
const doc = fs.readFileSync(path.join(__dirname,
    '../../../docs/research/birdhouse_v1_uart_recovery_20261205/NEXT_PHYSICAL_TEST.md'), 'utf8');
const [command] = doc.match(/(?<=```powershell\n)[^\n]+/g);
const body = command.slice(4, -2)
    .replace("New-Object System.IO.Ports.SerialPort -ArgumentList @('COM6',921600,'None',8,'One')", 'port')
    .replace('New-Object byte[] 4096', 'new Uint8Array(4096)')
    .replace('[Diagnostics.Stopwatch]::StartNew()', 'clock')
    .replaceAll('[Math]::Min', 'Math.min')
    .replace("Write-Output 'OPEN COM6'", "print('OPEN COM6')")
    .replace("Write-Output 'CAP'", "print('CAP')")
    .replace('Write-Output ("RX t_ms={0} n={1}" -f $sw.ElapsedMilliseconds,$got)', 'chunk($got)')
    .replace('Write-Output ("STOP {0}" -f $_.Exception.GetType().Name)', "print('STOP')")
    .replace('Write-Output ("RX_BYTES={0}" -f $used)', 'total($used)')
    .replace('Write-Output ([BitConverter]::ToString($b,0,$used))', 'hex($b,0,$used)')
    .replace('Start-Sleep -Milliseconds 20', 'sleep(20)')
    .replaceAll('$true', 'true').replaceAll('$false', 'false')
    .replaceAll(' -and ', ' && ').replaceAll(' -lt ', ' < ').replaceAll(' -gt ', ' > ')
    .replaceAll(' -le ', ' <= ').replaceAll(' -eq ', ' === ');

function run(bytes, fault) {
    const clock = {ElapsedMilliseconds: 0};
    const log = [];
    let opens = 0, closes = 0, read = 0;
    const port = {
        Open() {
            opens++;
            assert.deepEqual([this.Handshake, this.DtrEnable, this.RtsEnable, this.DiscardNull,
                this.ParityReplace, this.ReadTimeout], ['None', true, false, false, 0, 200]);
            if (fault === 'open') throw Error();
        },
        get BytesToRead() { return bytes.length - read; },
        Read(buf, offset, n) {
            if (read && fault === 'read') throw Error();
            if (fault === 'no progress') return 0;
            assert.equal(offset, read);
            assert.ok(n > 0 && n <= buf.length - offset);
            const size = Math.min(n, 100);
            buf.set(bytes.slice(read, read + size), offset);
            read += size;
            return size;
        },
        Dispose() { closes++; }
    };
    vm.runInNewContext(body, {port, clock, print: s => log.push(s),
        chunk: n => log.push(n), total: n => log.push('total ' + n),
        hex: (b, i, n) => log.push(Buffer.from(b.slice(i, i + n))),
        sleep: n => { clock.ElapsedMilliseconds += n; }},
        {timeout: 1000, contextCodeGeneration: {strings: false, wasm: false}});
    assert.deepEqual([opens, closes], [1, 1]);
    return {log, elapsed: clock.ElapsedMilliseconds};
}
test('quiet window expires once', () => {
    assert.deepEqual(run([]), {log: ['OPEN COM6', 'total 0'], elapsed: 15000});
});
test('partial byte reads preserve nulls and high bits', () => {
    const bytes = Buffer.from(Array.from({length: 241}, (_, i) => i));
    assert.deepEqual(run(bytes).log, ['OPEN COM6', 100, 100, 41, 'total 241', bytes]);
});
test('byte cap ends early', () => {
    const {log, elapsed} = run(Buffer.alloc(5000, 255));
    assert.deepEqual(log.slice(-3), ['CAP', 'total 4096', Buffer.alloc(4096, 255)]);
    assert.ok(elapsed < 15000);
});
test('failed open disposes once', () => assert.deepEqual(run([], 'open').log, ['STOP', 'total 0']));
test('failed read preserves prefix', () => {
    assert.deepEqual(run(Buffer.alloc(130, 1), 'read').log,
        ['OPEN COM6', 100, 'STOP', 'total 100', Buffer.alloc(100, 1)]);
});
test('zero progress ends the read', () => {
    assert.deepEqual(run([1], 'no progress').log, ['OPEN COM6', 'STOP', 'total 0']);
});
