'use strict';
/*
 * Tests of the capability marks of the clients page.
 *
 *   node --test custom-feed/luci-app-prplmesh/tests/clients.test.js
 */
const test = require('node:test');
const assert = require('node:assert');
const fs = require('fs');
const path = require('path');

const VIEW = path.join(__dirname, '../htdocs/luci-static/resources/view/prplmesh/clients.js');

function loadCapFlag() {
	const E = (tag, attrs, children) => ({ tag, attrs, children: [].concat(children == null ? [] : children) });
	let src = fs.readFileSync(VIEW, 'utf8').replace(/^'require [^']*';$/mg, '').replace(/^'use strict';/m, '');
	src = src.replace(/^return view\.extend\(/m, 'module.exports = (') + '\nmodule.exports.capFlag = capFlag;';
	const mod = {};
	new Function('module', 'L', '_', 'E', 'pm', 'poll', 'dom', 'ui', 'view', src)(mod, {}, s => s, E, {}, {}, {}, {}, {});
	return mod.exports.capFlag;
}

const capFlag = loadCapFlag();

test('supported is a green check', () => {
	const n = capFlag(true);
	assert.strictEqual(n.children[0], '✓');
	assert.match(n.attrs.style, /green/);
});

test('table mode only is a yellow check explained on hover', () => {
	const n = capFlag('table');
	assert.deepStrictEqual(n.children, ['✓']);
	assert.match(n.attrs.style, /#d4a000/);
	assert.match(n.attrs.title, /table mode/);
	assert.match(n.attrs.title, /last scan/);
});

test('not supported and unknown', () => {
	assert.strictEqual(capFlag(false).children[0], '✗');
	assert.strictEqual(capFlag(undefined).children[0], '?');
});
