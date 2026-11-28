'use strict';
/*
 * Tests of the agent capabilities table of the EasyMesh status page.
 *
 *   node --test custom-feed/luci-app-prplmesh/tests/status.test.js
 */
const test = require('node:test');
const assert = require('node:assert');
const fs = require('fs');
const path = require('path');

const VIEW = path.join(__dirname, '../htdocs/luci-static/resources/view/prplmesh/status.js');

function loadView() {
	String.prototype.format = function(...a) { let i = 0; return this.replace(/%[sd]/g, () => String(a[i++])); };
	const E = (tag, attrs, children) => {
		if (Array.isArray(attrs) || typeof attrs != 'object' || attrs == null) { children = attrs; attrs = {}; }
		return { tag, attrs, children: [].concat(children == null ? [] : children) };
	};
	let src = fs.readFileSync(VIEW, 'utf8').replace(/^'require [^']*';$/mg, '').replace(/^'use strict';/m, '');
	src = src.replace(/^return view\.extend\(/m, 'module.exports = (');
	const mod = {};
	new Function('module', 'L', '_', 'E', 'pm', 'poll', 'dom', 'fs', 'view', src)(mod, {}, s => s, E, {}, {}, {}, {}, {});
	return mod.exports;
}

const text = n => n == null ? '' : (typeof n == 'string' ? n : n.children.map(text).join(' '));
const rows = t => t.children.find(c => c.tag == 'table').children.slice(1).map(text);

const nodes = [
	{ gateway: true, name: 'GW_MASTER', almac: 'b6:4b:d6:2d:d7:1a' },
	{ gateway: false, name: 'TP-Link', almac: 'c0:3a:55:7c:2e:a8' }
];
const features = JSON.stringify({
	'b6:4b:d6:2d:d7:1a': { prplmesh: true, beacon_metrics: 'works', beacon_metrics_in_use: true, btm_steering: 'works',
		btm_steering_in_use: true, association_events: 'yes', unassociated_metrics: true, agent_initiated_steering: false },
	'c0:3a:55:7c:2e:a8': { prplmesh: false, beacon_metrics: 'not working', beacon_metrics_in_use: false, btm_steering: 'not working',
		btm_steering_in_use: false, association_events: 'no', unassociated_metrics: false, agent_initiated_steering: true }
});

test('router row: everything works', () => {
	const r = rows(loadView().renderFeatures(nodes, features));
	assert.match(r[0], /Router/);
	assert.match(r[0], /prplMesh/);
	assert.equal((r[0].match(/works/g) || []).length, 2);
	assert.match(r[0], /yes/);
});

test('TP-Link row: what it does not do is shown', () => {
	const r = rows(loadView().renderFeatures(nodes, features));
	assert.match(r[1], /TP-Link/);
	assert.equal((r[1].match(/not working/g) || []).length, 2);
	assert.match(r[1], /learned from its reports/);
	assert.match(r[1], /advertised/);
});

test('a broken feature being retried says so', () => {
	const f = JSON.parse(features);
	f['c0:3a:55:7c:2e:a8'].btm_steering_in_use = true;
	const r = rows(loadView().renderFeatures(nodes, JSON.stringify(f)));
	assert.match(r[1], /retrying/);
});

test('untried features', () => {
	const f = { 'c0:3a:55:7c:2e:a8': { prplmesh: false, beacon_metrics: 'unknown', btm_steering: 'unknown', association_events: 'unknown' } };
	const r = rows(loadView().renderFeatures(nodes, JSON.stringify(f)));
	assert.match(r[0], /not tried yet/);
	assert.match(r[0], /not seen yet/);
});

test('no data: nothing shown', () => {
	const out = loadView().renderFeatures(nodes, 'garbage');
	assert.equal(out.children.length, 0);
});
