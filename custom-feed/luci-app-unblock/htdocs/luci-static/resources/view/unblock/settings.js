'use strict';
'require view';
'require form';
'require fs';
'require ui';
'require uci';
'require tools.widgets as widgets';

/*
 * No regular expression literals in this file: the minifier of the LuCI
 * build (jsmin) mangles some (tests/minify.test.js).
 */

/* Section names become nftables set names: letters, digits, underscore. */
function validName(name) {
	const allowed = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_';
	return !!name && name.length <= 24 && name.split('').every(c => allowed.indexOf(c) >= 0);
}

function validUrl(url) {
	url = url || '';
	if (url.indexOf('http://') != 0 && url.indexOf('https://') != 0)
		return false;
	return !['\'', '"', ' ', '\t', '\n'].some(c => url.indexOf(c) >= 0) && url.length > 8;
}

function exitChoices(sections) {
	return sections.filter(s => validName(s['.name'])).map(s => [s['.name'],
		s.interface ? '%s (%s)'.format(s['.name'], s.interface) : '%s (%s)'.format(s['.name'], _('no interface'))]);
}

/* First paragraph of the comment heading an example file. */
function exampleSummary(text) {
	const out = [];

	for (const line of (text || '').split('\n')) {
		if (line.charAt(0) != '#')
			break;
		const words = line.substring(1).trim();
		if (!words) {
			if (out.length)
				break;
			continue;
		}
		out.push(words);
	}
	return out.join(' ');
}

function shorten(text, max) {
	text = text || '';
	return text.length > max ? text.substring(0, max - 1) + '…' : text;
}

function countText(value, one, many) {
	const n = [].concat(value || []).length;
	return n == 1 ? one : many.format(n);
}

function gridSection(m, type, title, description) {
	const s = m.section(form.GridSection, type, title, description);
	s.addremove = true;
	s.anonymous = false;
	s.nodescriptions = true;
	s.addbtntitle = _('Add…');
	const parent = s.handleAdd;
	s.handleAdd = function(ev, name) {
		if (!validName(name || '')) {
			ui.addNotification(null, E('p', _('Use only letters, digits and "_" (24 at most) in the name.')), 'warning');
			return;
		}
		return parent.call(this, ev, name);
	};
	return s;
}

function exitOption(s, exits) {
	const o = s.option(form.ListValue, 'exit', _('Exit'));
	exits.forEach(e => o.value(e[0], e[1]));
	o.rmempty = false;
	return o;
}

function checkOption(s, checks, title, description) {
	const o = s.option(form.ListValue, 'check', title, description);
	o.value('', _('none'));
	checks.forEach(c => o.value(c, c));
	return o;
}

function enabledOption(s) {
	const o = s.option(form.Flag, 'enabled', _('Enabled'));
	o.default = '1';
	o.editable = true;
	return o;
}

function numberOption(s, name, title, datatype, placeholder, description) {
	const o = s.option(form.Value, name, title, description);
	o.datatype = datatype;
	if (placeholder)
		o.placeholder = placeholder;
	o.modalonly = true;
	return o;
}

return view.extend({
	load() {
		return L.resolveDefault(fs.list('/usr/share/unblock/examples'), []).then(files => {
			const names = (files || []).filter(f => f.type == 'file').map(f => f.name).sort();
			return Promise.all([
				Promise.all(names.map(n => L.resolveDefault(fs.read('/usr/share/unblock/examples/' + n), '')
					.then(text => ({ name: n, summary: exampleSummary(text) })))),
				uci.load('unblock')
			]);
		});
	},

	renderExamples(examples) {
		if (!examples.length)
			return '';
		return E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('Examples')),
			E('div', { 'class': 'cbi-section-descr' },
				_('Adds the sources, detectors and checks of a case to the configuration. It doesn\'t enable anything nor change the interface of an exit: choose it below and enable the service.')),
			E('div', { 'class': 'cbi-section-node' }, examples.map(ex => E('div', { 'class': 'cbi-value' }, [
				E('label', { 'class': 'cbi-value-title' }, ex.name),
				E('div', { 'class': 'cbi-value-field' }, [
					E('button', {
						'class': 'cbi-button cbi-button-add',
						'click': ui.createHandlerFn(this, () => fs.exec('/usr/libexec/unblock/example', [ex.name])
							.then(res => {
								if (res.code)
									throw new Error(res.stderr || String(res.code));
								location.reload();
							})
							.catch(e => ui.addNotification(null, E('p', e.message), 'error')))
					}, _('Add to the configuration')),
					ex.summary ? E('div', { 'class': 'cbi-value-description' }, ex.summary) : ''
				])
			])))
		]);
	},

	render(data) {
		const examples = data[0];
		const exits = exitChoices(uci.sections('unblock', 'exit'));
		const checks = uci.sections('unblock', 'check').map(s => s['.name']);
		let m, s, o;

		m = new form.Map('unblock', _('Unblock'),
			_('Routes the addresses your ISP blocks through another exit (a VPN, another line), so that blocking a shared address doesn\'t take unrelated sites down. Nothing is configured by default: add an exit, then the lists, detectors and checks of your case, or start from an example.'));

		s = m.section(form.NamedSection, 'globals', 'globals', _('General'));
		s.tab('general', _('General'));
		s.tab('rechecks', _('Rechecks'));
		o = s.taboption('general', form.Flag, 'enabled', _('Enabled'),
			exits.length ? null : _('Add an exit first: without one nothing is routed.'));
		o = s.taboption('rechecks', form.Value, 'recheck_spacing', _('Seconds between rechecks'),
			_('Routed addresses are probed again one at a time, at most one every this many seconds.'));
		o.datatype = 'uinteger';
		o.placeholder = '120';
		o = s.taboption('rechecks', form.Value, 'recheck_initial', _('First recheck after (s)'),
			_('Then twice as long each time the address is still blocked.'));
		o.datatype = 'uinteger';
		o.placeholder = '1800';
		o = s.taboption('rechecks', form.Value, 'recheck_max', _('Longest wait between rechecks (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '43200';
		o = s.taboption('rechecks', form.Value, 'probe_spacing', _('Seconds between probes of detected addresses'));
		o.datatype = 'uinteger';
		o.placeholder = '5';
		o = s.taboption('rechecks', form.Value, 'ok_ttl', _('Remember addresses found not blocked for (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '21600';

		s = gridSection(m, 'exit', _('Exits'),
			_('Interfaces through which blocked addresses are routed. While an exit is down, its connections take the normal route.'));
		o = s.option(widgets.NetworkSelect, 'interface', _('Interface'));
		o.nocreate = true;
		o.rmempty = false;
		o.textvalue = function(sid) { return this.cfgvalue(sid) || _('none'); };

		s = gridSection(m, 'source', _('Lists'),
			_('Lists of blocked addresses published on the web. Each update replaces the addresses of the list; those it stops giving take the normal route again.'));
		enabledOption(s);
		exitOption(s, exits);
		o = s.option(form.ListValue, 'format', _('Format'));
		o.value('lines', _('Text: one address or range per line'));
		o.value('json', _('JSON'));
		o.textvalue = function(sid) { return this.cfgvalue(sid) == 'json' ? 'JSON' : _('Text'); };
		o = s.option(form.Value, 'url', _('URL'));
		o.rmempty = false;
		o.validate = (id, v) => validUrl(v) || _('An http:// or https:// address without spaces or quotes');
		o.textvalue = function(sid) { return shorten(this.cfgvalue(sid), 48); };
		o = s.option(form.Value, 'items', _('Items'), _('JSON path of the array whose elements are the items, e.g. "data" (empty: the document is the array).'));
		o.depends('format', 'json');
		o.modalonly = true;
		o = s.option(form.Value, 'ip', _('Address'), _('Path of the address in an item, e.g. "ip" (empty: the item is the address).'));
		o.depends('format', 'json');
		o.modalonly = true;
		o = s.option(form.Value, 'condition', _('Condition'), _('Optional path of a value the item must have, e.g. "stateChanges[-1].state" ([-1] is the last element).'));
		o.depends('format', 'json');
		o.modalonly = true;
		o = s.option(form.Value, 'condition_value', _('Condition value'), _('e.g. "true"'));
		o.depends('format', 'json');
		o.modalonly = true;
		numberOption(s, 'interval', _('Update every (s)'), 'min(60)', '300');
		numberOption(s, 'stale_after', _('Not updating after (s)'), 'uinteger', '21600',
			_('From then on its addresses are rechecked one by one.'));
		o = checkOption(s, checks, _('Recheck with'), _('Check used while the list doesn\'t update.'));
		o.modalonly = true;

		s = gridSection(m, 'detector', _('Detectors'),
			_('Look at the answer accepting each connection from these ranges; when it doesn\'t look like the real server, the router checks the address once and, if it is blocked, routes it.'));
		enabledOption(s);
		exitOption(s, exits);
		checkOption(s, checks, _('Confirm with'));
		o = s.option(form.DynamicList, 'range', _('Ranges'));
		o.datatype = 'or(cidr,ipaddr)';
		o.textvalue = function(sid) { return countText(this.cfgvalue(sid), _('1 range'), _('%d ranges')); };
		o = s.option(form.ListValue, 'mode', _('Mode'));
		o.value('expect', _('Expected answer: detect what differs'));
		o.value('suspect', _('Suspicious answer: detect what matches'));
		o.modalonly = true;
		numberOption(s, 'mss', _('MSS (IPv4)'), 'uinteger');
		numberOption(s, 'mss6', _('MSS (IPv6)'), 'uinteger');
		numberOption(s, 'wscale', _('Window scale'), 'range(0,14)');
		numberOption(s, 'window', _('Window'), 'uinteger');
		numberOption(s, 'ttl', _('TTL / hop limit'), 'range(1,255)');

		s = gridSection(m, 'check', _('Checks'),
			_('How the router confirms that an address is blocked: it connects to it itself, through the normal route. "unblockd probe ADDRESS" shows how an address answers.'));
		o = s.option(form.ListValue, 'type', _('Type'));
		o.value('tls', _('TLS: answer to a name the real server can\'t know'));
		o.value('fingerprint', _('TCP fingerprint'));
		o.textvalue = function(sid) { return this.cfgvalue(sid) == 'fingerprint' ? _('TCP fingerprint') : 'TLS'; };
		o = s.option(form.Value, 'port', _('Port'));
		o.datatype = 'port';
		o.placeholder = '443';
		o = s.option(form.Value, 'sni', _('Name'));
		o.placeholder = 'unblock-probe.invalid';
		o.depends('type', 'tls');
		o.modalonly = true;
		o = s.option(form.ListValue, 'blocked_if', _('Blocked when it answers with'));
		o.value('handshake', _('a handshake (certificate)'));
		o.value('alert', _('an alert'));
		o.depends('type', 'tls');
		o.modalonly = true;
		o = numberOption(s, 'wscale', _('Expected window scale'), 'range(0,14)');
		o.depends('type', 'fingerprint');
		o = numberOption(s, 'mss', _('Expected MSS'), 'uinteger');
		o.depends('type', 'fingerprint');
		numberOption(s, 'timeout', _('Timeout (s)'), 'range(1,30)', '3');

		s = gridSection(m, 'static', _('Fixed addresses'), _('Addresses always routed through an exit.'));
		exitOption(s, exits);
		o = s.option(form.DynamicList, 'address', _('Addresses'));
		o.datatype = 'or(cidr,ipaddr)';
		o.textvalue = function(sid) { return countText(this.cfgvalue(sid), _('1 address'), _('%d addresses')); };

		return m.render().then(node => {
			const descr = node.querySelector('.cbi-map-descr');
			const ex = this.renderExamples(examples);

			if (ex && descr)
				descr.parentNode.insertBefore(ex, descr.nextSibling);
			return node;
		});
	}
});
