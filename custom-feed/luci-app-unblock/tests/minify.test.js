'use strict';
/*
 * The views must survive the minifier of the LuCI build (jsmin), which
 * mangles some regular expression literals.
 *
 *   node --test custom-feed/luci-app-unblock/tests/minify.test.js
 */
const test = require('node:test');
const assert = require('node:assert');
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const vm = require('vm');

const JSMIN = path.join(__dirname, '../../../staging_dir/hostpkg/bin/jsmin');
const VIEWS = path.join(__dirname, '../htdocs/luci-static/resources/view/unblock');

for (const view of fs.readdirSync(VIEWS)) {
	test(`${view} still parses once minified`, { skip: !fs.existsSync(JSMIN) && 'jsmin not built' }, () => {
		const out = execFileSync(JSMIN, { input: fs.readFileSync(path.join(VIEWS, view)) }).toString();
		assert.doesNotThrow(() => new vm.Script(`(function() { ${out} })`));
	});
}
