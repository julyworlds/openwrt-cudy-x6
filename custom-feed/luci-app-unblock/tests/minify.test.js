'use strict';
/*
 * The views must survive the minifier of the LuCI build (jsmin), which
 * mangles some regular expression literals.
 *
 *   OPENWRT_TREE=/path/to/openwrt node --test luci-app-unblock/tests/minify.test.js
 * (skipped when the tree has no jsmin built)
 */
const test = require('node:test');
const assert = require('node:assert');
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const vm = require('vm');

const TREE = process.env.OPENWRT_TREE || path.join(__dirname, '../../..');
const JSMIN = path.join(TREE, 'staging_dir/hostpkg/bin/jsmin');
const VIEWS = path.join(__dirname, '../htdocs/luci-static/resources/view/unblock');

for (const view of fs.readdirSync(VIEWS)) {
	test(`${view} still parses once minified`, { skip: !fs.existsSync(JSMIN) && 'jsmin not built' }, () => {
		const out = execFileSync(JSMIN, { input: fs.readFileSync(path.join(VIEWS, view)) }).toString();
		assert.doesNotThrow(() => new vm.Script(`(function() { ${out} })`));
	});
}
