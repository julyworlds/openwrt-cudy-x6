'use strict';
/* Loads a LuCI view outside LuCI and returns its top-level functions. */
const fs = require('fs');
const path = require('path');

String.prototype.format = function(...args) {
	let i = 0;
	return this.replace(/%[sd]/g, () => String(args[i++]));
};

module.exports = function load(view, names) {
	const file = path.join(__dirname, '../htdocs/luci-static/resources/view/unblock', view);
	let src = fs.readFileSync(file, 'utf8').replace(/^'require [^']*';$/mg, '').replace(/^'use strict';/m, '');
	src = src.replace(/^return view\.extend\(/m, 'module.exports.view = (') +
		'\n' + names.map(n => `module.exports.${n} = ${n};`).join('\n');
	const mod = { exports: {} };
	const E = (tag, attrs, children) => ({ tag, attrs, children: [].concat(children == null ? [] : children) });
	new Function('module', 'L', '_', 'E', 'view', 'poll', 'dom', 'fs', 'uci', 'ui', 'form', 'widgets', src)(
		mod, {}, s => s, E, {}, {}, {}, {}, {}, {}, {}, {});
	return mod.exports;
};
