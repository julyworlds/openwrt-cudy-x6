'use strict';
/*
 *   node --test custom-feed/luci-app-unblock/tests/settings.test.js
 */
const test = require('node:test');
const assert = require('node:assert');
const load = require('./load');

const v = load('settings.js', ['validName', 'exitChoices']);

test('section names usable as set names', () => {
	assert.ok(v.validName('hayahora'));
	assert.ok(v.validName('vpn_2'));
	assert.ok(!v.validName('my-list'));
	assert.ok(!v.validName(''));
	assert.ok(!v.validName('a'.repeat(25)));
});

test('exit choices show their interface', () => {
	assert.deepStrictEqual(v.exitChoices([
		{ '.name': 'vpn', interface: 'vpnNoInternet' },
		{ '.name': 'spare' },
		{ '.name': 'bad-name', interface: 'wan2' }
	]), [['vpn', 'vpn (vpnNoInternet)'], ['spare', 'spare (no interface)']]);
});
