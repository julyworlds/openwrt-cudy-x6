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

test('list addresses: http or https, no spaces or quotes', () => {
	const u = load('settings.js', ['validUrl']).validUrl;
	assert.ok(u('https://hayahora.futbol/estado/data.json'));
	assert.ok(u('http://example.org/list.txt'));
	assert.ok(!u('ftp://example.org/list.txt'));
	assert.ok(!u('https://a b'));
	assert.ok(!u("https://a'b"));
	assert.ok(!u(''));
	assert.ok(!u(undefined));
});

test('section help is escaped HTML', () => {
	const h = load('settings.js', ['help']).help;
	assert.strictEqual(h('a <b> & c'), '<p>a &lt;b&gt; &amp; c</p>');
	assert.match(h('p', ['x <y>']), /<ul [^>]*><li>x &lt;y&gt;<\/li><\/ul>/);
	assert.match(h('p', ['one', 'two'], true), /^<p>p<\/p><ol [^>]*decimal[^>]*><li>one<\/li><li>two<\/li><\/ol>$/);
});
