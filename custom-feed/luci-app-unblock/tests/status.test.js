'use strict';
/*
 *   node --test custom-feed/luci-app-unblock/tests/status.test.js
 */
const test = require('node:test');
const assert = require('node:assert');
const load = require('./load');

const v = load('status.js', ['duration', 'ago', 'until', 'problems', 'sourceRows', 'routedRows']);
const now = 1795969600;

test('durations', () => {
	assert.strictEqual(v.duration(42), '42 s');
	assert.strictEqual(v.duration(300), '5 min');
	assert.strictEqual(v.duration(7200), '2 h');
	assert.strictEqual(v.duration(3 * 86400), '3 days');
	assert.strictEqual(v.duration(-5), '0 s');
	assert.strictEqual(v.ago(0, now), 'never');
	assert.strictEqual(v.ago(now - 120, now), '2 min ago');
	assert.strictEqual(v.until(now + 1800, now), 'in 30 min');
	assert.strictEqual(v.until(now - 1, now), 'now');
});

test('nothing configured: says what to do', () => {
	const p = v.problems(false, [], null);
	assert.strictEqual(p.length, 2);
	assert.match(p[0], /disabled/);
	assert.match(p[1], /No exit/);
});

test('enabled with an exit but not running', () => {
	assert.match(v.problems(true, [{ interface: 'vpn' }], null)[0], /not running/);
	assert.deepStrictEqual(v.problems(true, [{ interface: 'vpn' }], { sources: [] }), []);
});

const status = {
	probes: 3, pending: 0,
	sources: [{ id: 'hayahora', exit: 'vpn', addresses: 608, status: 'updated', last_ok: now - 60, last_try: now - 60, stale: false },
		{ id: 'old', exit: 'vpn', addresses: 10, status: 'error 503', last_ok: now - 90000, last_try: now - 30, stale: true }],
	routed: [{ ip: '1.1.1.1', detector: 'cloudflare', exit: 'vpn', since: now - 600, next_check: now + 1200 },
		{ ip: '2.2.2.2', detector: 'cloudflare', exit: 'vpn', since: now - 60, next_check: now + 1740 }]
};

test('source rows', () => {
	const rows = v.sourceRows(status, now);
	assert.deepStrictEqual(rows[0], ['hayahora', 'vpn', '608', 'updated', '1 min ago', '1 min ago']);
	assert.match(rows[1][3], /not updating/);
	assert.deepStrictEqual(v.sourceRows(null, now), []);
});

test('routed rows, newest first', () => {
	const rows = v.routedRows(status, now);
	assert.strictEqual(rows[0][0], '2.2.2.2');
	assert.deepStrictEqual(rows[1], ['1.1.1.1', 'cloudflare', 'vpn', '10 min ago', 'in 20 min']);
	assert.deepStrictEqual(v.routedRows({}, now), []);
});
