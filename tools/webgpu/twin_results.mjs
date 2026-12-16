// The fixture page reports one status per family, optional indented measurements,
// then a single summary. Missing browser output must not turn a timeout into success.
export function twinFailures(lines, expected, misses, adapter = '') {
    const errors = [];
    const families = new Set();
    const summaries = [];
    if (!Number.isSafeInteger(expected) || expected < 1) errors.push('expected a positive family count');
    if (adapter) {
        const devices = lines.filter(line => line.startsWith('TWINS device: '));
        if (devices.length !== 1 || !devices[0].slice('TWINS device: '.length).toLowerCase().includes(adapter.toLowerCase()))
            errors.push(`expected adapter "${adapter}", received ${devices.join(', ') || 'none'}`);
    }
    if (misses) errors.push(`${misses} missing shader programs`);
    for (const line of lines) {
        if (/^(?:pageerror:|TWINS SKIP:)/.test(line)) errors.push(line);
        const summary = /^TWINS (\d+)\/(\d+) passed, (\d+) skipped$/.exec(line);
        if (summary) {
            summaries.push(summary);
            continue;
        }
        // Measurement lines have three spaces after the family name.
        if (!line.startsWith('TWIN ') || /^TWIN \S+   /.test(line)) continue;
        const status = /^TWIN (\S+) (PASS|FAIL|SKIP)(?: .*)?$/.exec(line);
        if (!status || status[2] !== 'PASS') errors.push(line);
        if (!status) continue;
        if (summaries.length) errors.push('result after summary');
        if (families.has(status[1])) errors.push(`duplicate family ${status[1]}`);
        families.add(status[1]);
    }
    if (families.size !== expected) errors.push(`expected ${expected} families, received ${families.size}`);
    if (summaries.length !== 1) errors.push('expected exactly one final summary');
    else {
        const [, passed, total, skipped] = summaries[0].map(Number);
        if (passed !== expected || total !== expected || skipped !== 0) errors.push(summaries[0][0]);
    }
    return errors;
}
