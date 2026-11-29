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

function shorten(text, max) {
	text = text || '';
	return text.length > max ? text.substring(0, max - 1) + '…' : text;
}

function countText(value, one, many) {
	const n = [].concat(value || []).length;
	return n == 1 ? one : many.format(n);
}

/*
 * Section help: a paragraph and a list of points. LuCI puts section
 * descriptions in place as HTML, so the text is escaped here.
 */
function escapeHtml(text) {
	return String(text).split('&').join('&amp;').split('<').join('&lt;').split('>').join('&gt;');
}

function help(paragraph, points, ordered) {
	const tag = ordered ? 'ol' : 'ul';

	return '<p>' + escapeHtml(paragraph) + '</p>' + (points && points.length
		? '<' + tag + ' style="margin:.3em 0 .6em 1.5em;list-style:' + (ordered ? 'decimal' : 'disc') + '">' +
			points.map(p => '<li>' + escapeHtml(p) + '</li>').join('') + '</' + tag + '>'
		: '');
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
		return uci.load('unblock');
	},

	render() {
		const exits = exitChoices(uci.sections('unblock', 'exit'));
		const checks = uci.sections('unblock', 'check').map(s => s['.name']);
		let m, s, o;

		m = new form.Map('unblock', _('Unblock'), help(
			_('Routes the addresses your ISP blocks through another exit (a VPN, another line), so that blocking a shared address doesn\'t take unrelated sites down. Only new connections to those addresses change route; everything else goes as usual. Nothing is configured by default. To set it up:'), [
				_('Exits: add the interface blocked addresses go through.'),
				_('Lists and detectors: say which addresses are blocked. A list gives them from the web; a detector notices them by how they answer.'),
				_('Checks: say how the router confirms a block before routing a detected address, and while a list doesn\'t update.'),
				_('Enable the service below and save.')
			], true));

		s = m.section(form.TableSection, 'globals', _('Service'), help(
			_('Routed addresses are checked again one at a time, first after "First recheck", then twice as long each time they are still blocked, up to "Longest wait"; when they are no longer blocked they go back to the normal route.')));
		s.anonymous = true;
		s.addremove = false;
		o = s.option(form.Flag, 'enabled', _('Enabled'));
		o = s.option(form.Value, 'recheck_initial', _('First recheck (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '1800';
		o = s.option(form.Value, 'recheck_max', _('Longest wait (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '43200';
		o = s.option(form.Value, 'recheck_spacing', _('One recheck every (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '120';
		o = s.option(form.Value, 'probe_spacing', _('One probe every (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '5';
		o = s.option(form.Value, 'ok_ttl', _('Trust a clean check for (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '21600';

		s = gridSection(m, 'exit', _('Exits'), help(
			_('Where blocked addresses are routed. Add one for each interface you want to use, usually a VPN that isn\'t blocked; lists, detectors and fixed addresses each choose one.'), [
				_('Name: any (letters, digits and "_"); it is how the other sections refer to it.'),
				_('Interface: a network interface of the router (VPN, second line, mobile).'),
				_('While the interface is down its connections take the normal route, so nothing breaks; blocked sites just stay blocked.')
			]));
		o = s.option(widgets.NetworkSelect, 'interface', _('Interface'));
		o.nocreate = true;
		o.rmempty = false;
		o.textvalue = function(sid) { return this.cfgvalue(sid) || _('none'); };

		s = gridSection(m, 'source', _('Lists'), help(
			_('Lists of blocked addresses published on the web. Add one for each list you trust; its addresses are routed while it gives them and go back to the normal route when it stops giving them.'), [
				_('Text format: one address or range per line ("#" starts a comment).'),
				_('JSON format: "Items" is the path of the array of entries, "Address" the field with the address, and "Condition" an optional field the entry must have with "Condition value" (e.g. only the ones whose last state is "true"). Paths use dots and positions: data, stateChanges[-1].state ([-1] is the last element).'),
				_('It is downloaded every "Update every" seconds and only processed when it changed.'),
				_('If it can\'t be downloaded for "Not updating after" seconds, its addresses are rechecked one by one with "Recheck with", so a dead list doesn\'t keep routing addresses that are no longer blocked.')
			]));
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
		o = s.option(form.Value, 'items', _('Items'), _('Path of the array whose elements are the entries, e.g. "data" (empty: the document itself is the array).'));
		o.depends('format', 'json');
		o.modalonly = true;
		o = s.option(form.Value, 'ip', _('Address'), _('Path of the address in an entry, e.g. "ip" (empty: the entry is the address).'));
		o.depends('format', 'json');
		o.modalonly = true;
		o = s.option(form.Value, 'condition', _('Condition'), _('Optional path of a value the entry must have, e.g. "stateChanges[-1].state" ([-1] is the last element, [*] any).'));
		o.depends('format', 'json');
		o.modalonly = true;
		o = s.option(form.Value, 'condition_value', _('Condition value'), _('The value it must have, e.g. "true".'));
		o.depends('format', 'json');
		o.modalonly = true;
		numberOption(s, 'interval', _('Update every (s)'), 'min(60)', '300');
		numberOption(s, 'stale_after', _('Not updating after (s)'), 'uinteger', '21600',
			_('From then on its addresses are rechecked one by one.'));
		o = checkOption(s, checks, _('Recheck with'), _('Check used while the list doesn\'t update; without one its addresses stay routed.'));
		o.modalonly = true;

		s = gridSection(m, 'detector', _('Detectors'), help(
			_('Notice blocked addresses that no list has. Add one for each provider whose addresses get blocked (for example a CDN): only the answers accepting connections to its ranges are looked at, so the rest of your traffic isn\'t analysed.'), [
				_('Ranges: the address ranges of the provider.'),
				_('Expected answer: the values its real servers answer with (MSS, window scale, window, TTL); an answer that differs comes from something else, like blocking equipment. "Suspicious answer" is the opposite: the values of the blocking equipment.'),
				_('To get the values, run "unblockd probe ADDRESS" on the router with an address of the provider that works, and with one that is blocked.'),
				_('An address that doesn\'t match is checked once with "Confirm with", and only routed if the check says it is blocked.')
			]));
		enabledOption(s);
		exitOption(s, exits);
		checkOption(s, checks, _('Confirm with'));
		o = s.option(form.DynamicList, 'range', _('Ranges'), _('Address ranges of the provider, e.g. 104.16.0.0/13.'));
		o.datatype = 'or(cidr,ipaddr)';
		o.textvalue = function(sid) { return countText(this.cfgvalue(sid), _('1 range'), _('%d ranges')); };
		o = s.option(form.ListValue, 'mode', _('Mode'));
		o.value('expect', _('Expected answer: detect what differs'));
		o.value('suspect', _('Suspicious answer: detect what matches'));
		o.modalonly = true;
		numberOption(s, 'mss', _('MSS (IPv4)'), 'uinteger', null, _('Maximum segment size the server announces over IPv4. Empty: not compared.'));
		numberOption(s, 'mss6', _('MSS (IPv6)'), 'uinteger', null, _('The same over IPv6 (usually 20 less). Empty: not compared.'));
		numberOption(s, 'wscale', _('Window scale'), 'range(0,14)', null, _('Empty: not compared.'));
		numberOption(s, 'window', _('Window'), 'uinteger', null, _('Empty: not compared.'));
		numberOption(s, 'ttl', _('TTL / hop limit'), 'range(1,255)', null, _('It depends on where you are; usually better left empty.'));

		s = gridSection(m, 'check', _('Checks'), help(
			_('How the router confirms that an address is blocked: it connects to it itself, through the normal route, and looks at the answer. Detectors use one before routing an address, and lists while they don\'t update. Add one for each way of telling.'), [
				_('TLS: the router greets the address for a made-up name. The real servers of a shared provider refuse a name they don\'t host, while blocking equipment answers anything with its own certificate: then "Blocked when it answers with" is "a handshake".'),
				_('TCP fingerprint: compares the window scale and MSS of the answer with the expected ones.'),
				_('"unblockd probe ADDRESS" on the router shows how an address answers.')
			]));
		o = s.option(form.ListValue, 'type', _('Type'));
		o.value('tls', _('TLS: answer to a name the real server can\'t know'));
		o.value('fingerprint', _('TCP fingerprint'));
		o.textvalue = function(sid) { return this.cfgvalue(sid) == 'fingerprint' ? _('TCP fingerprint') : 'TLS'; };
		o = s.option(form.Value, 'port', _('Port'));
		o.datatype = 'port';
		o.placeholder = '443';
		o = s.option(form.Value, 'sni', _('Name'), _('A name no real server hosts.'));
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
		o = numberOption(s, 'mss', _('Expected MSS'), 'uinteger', null, _('As "unblockd probe" shows it (the announced MSS minus TCP options).'));
		o.depends('type', 'fingerprint');
		numberOption(s, 'timeout', _('Timeout (s)'), 'range(1,30)', '3');

		s = gridSection(m, 'static', _('Fixed addresses'), help(
			_('Addresses always routed through an exit, whether or not a list or detector finds them: for example a service you know is blocked.')));
		exitOption(s, exits);
		o = s.option(form.DynamicList, 'address', _('Addresses'), _('Addresses or ranges.'));
		o.datatype = 'or(cidr,ipaddr)';
		o.textvalue = function(sid) { return countText(this.cfgvalue(sid), _('1 address'), _('%d addresses')); };

		return m.render().then(node => E('div', {}, [node, this.renderProfile()]));
	},

	renderProfile() {
		const PROFILE = '/usr/libexec/unblock/profile';
		const UPLOAD = '/tmp/unblock-profile.conf';

		const exportProfile = () => fs.exec(PROFILE, ['export']).then(res => {
			if (res.code)
				throw new Error(res.stderr || String(res.code));
			const link = E('a', {
				'href': URL.createObjectURL(new Blob([res.stdout], { type: 'text/plain' })),
				'download': 'unblock.conf'
			});
			document.body.appendChild(link);
			link.click();
			link.remove();
		}).catch(e => ui.addNotification(null, E('p', e.message), 'error'));

		const importProfile = () => ui.uploadFile(UPLOAD)
			.then(() => fs.exec(PROFILE, ['import', UPLOAD]))
			.then(res => {
				if (res.code)
					throw new Error(res.stderr || String(res.code));
				location.reload();
			})
			.catch(e => {
				if (e && e.message)
					ui.addNotification(null, E('p', _('The profile was not imported: %s').format(e.message)), 'error');
			});

		return E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('Profile')),
			E('div', { 'class': 'cbi-section-descr' }, help(
				_('A profile is a file with exits, lists, detectors and checks, in the format of /etc/config/unblock: to keep the configuration of a case, move it to another router or share it.'), [
					_('Export downloads the current configuration (saved changes only).'),
					_('Import adds the sections of a file: each one replaces the section of the same name, the others are kept. Files with other kinds of sections are refused.')
				])),
			E('div', { 'class': 'cbi-section-node' }, [
				E('div', { 'class': 'cbi-value' }, [
					E('label', { 'class': 'cbi-value-title' }, _('Profile file')),
					E('div', { 'class': 'cbi-value-field' }, [
						E('button', { 'class': 'cbi-button cbi-button-action', 'style': 'margin-right:.5em',
							'click': ui.createHandlerFn(this, exportProfile) }, _('Export')),
						E('button', { 'class': 'cbi-button cbi-button-apply',
							'click': ui.createHandlerFn(this, importProfile) }, _('Import…'))
					])
				])
			])
		]);
	}
});
