'use strict';
'require view';
'require form';
'require fs';
'require ui';
'require uci';
'require tools.widgets as widgets';

/* Section names become nftables set names: letters, digits, underscore. */
function validName(name) {
	const allowed = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_';
	return !!name && name.length <= 24 && name.split('').every(c => allowed.indexOf(c) >= 0);
}

/* No regular expression literals here: the build minifier (jsmin) mangles some. */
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

function addExitOption(s, exits) {
	const o = s.option(form.ListValue, 'exit', _('Exit'));
	exits.forEach(e => o.value(e[0], e[1]));
	o.rmempty = false;
	return o;
}

function addCheckOption(s, checks, title, description) {
	const o = s.option(form.ListValue, 'check', title, description);
	o.value('', _('none'));
	checks.forEach(c => o.value(c, c));
	return o;
}

function namedSection(m, type, title, description) {
	const s = m.section(form.TypedSection, type, title, description);
	s.addremove = true;
	s.anonymous = false;
	s.addbtntitle = _('Add');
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

return view.extend({
	load() {
		return Promise.all([
			L.resolveDefault(fs.list('/usr/share/unblock/examples'), []),
			uci.load('unblock')
		]);
	},

	render(data) {
		const examples = (data[0] || []).filter(f => f.type == 'file').map(f => f.name);
		const exits = exitChoices(uci.sections('unblock', 'exit'));
		const checks = uci.sections('unblock', 'check').map(s => s['.name']);
		let m, s, o;

		m = new form.Map('unblock', _('Unblock'),
			_('Routes the addresses your ISP blocks through another exit (a VPN, another line), so that blocking a shared address doesn\'t take unrelated sites down. Nothing is configured by default: add an exit, then list sources, detectors and checks for your case, or load an example.'));

		s = m.section(form.NamedSection, 'globals', 'globals', _('General'));
		s.tab('general', _('General'));
		s.tab('advanced', _('Rechecks'));
		o = s.taboption('general', form.Flag, 'enabled', _('Enabled'));
		if (!exits.length)
			o.description = _('Add an exit first: without one nothing is routed.');
		o = s.taboption('advanced', form.Value, 'probe_spacing', _('Seconds between probes of detected addresses'));
		o.datatype = 'uinteger';
		o.placeholder = '5';
		o = s.taboption('advanced', form.Value, 'recheck_spacing', _('Seconds between rechecks'),
			_('Routed addresses are probed again one at a time, at most one every this many seconds.'));
		o.datatype = 'uinteger';
		o.placeholder = '120';
		o = s.taboption('advanced', form.Value, 'recheck_initial', _('First recheck after (s)'),
			_('Then twice as long each time the address is still blocked.'));
		o.datatype = 'uinteger';
		o.placeholder = '1800';
		o = s.taboption('advanced', form.Value, 'recheck_max', _('Longest wait between rechecks (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '43200';
		o = s.taboption('advanced', form.Value, 'ok_ttl', _('Remember addresses found not blocked for (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '21600';

		s = namedSection(m, 'exit', _('Exits'),
			_('Interfaces through which blocked addresses are routed. While an exit is down its connections take the normal route.'));
		o = s.option(widgets.NetworkSelect, 'interface', _('Interface'));
		o.nocreate = true;
		o.rmempty = false;

		s = namedSection(m, 'source', _('List sources'),
			_('Lists of blocked addresses published on the web. Each update replaces the addresses of the source; the ones it stops giving go back to the normal route.'));
		addExitOption(s, exits);
		o = s.option(form.Flag, 'enabled', _('Enabled'));
		o.default = '1';
		o = s.option(form.Value, 'url', _('URL'));
		o.datatype = 'string';
		o.rmempty = false;
		o.validate = (id, v) => validUrl(v) || _('An http:// or https:// address without spaces or quotes');
		o = s.option(form.ListValue, 'format', _('Format'));
		o.value('lines', _('Text: one address or range per line'));
		o.value('json', _('JSON'));
		o = s.option(form.Value, 'items', _('Items'), _('JSON path of the array whose elements are the items, e.g. "data" (empty: the document is the array).'));
		o.depends('format', 'json');
		o = s.option(form.Value, 'ip', _('Address'), _('Path of the address in an item, e.g. "ip" (empty: the item is the address).'));
		o.depends('format', 'json');
		o = s.option(form.Value, 'condition', _('Condition'), _('Optional path of a value the item must have, e.g. "stateChanges[-1].state" ([-1] is the last element).'));
		o.depends('format', 'json');
		o = s.option(form.Value, 'condition_value', _('Condition value'), _('e.g. "true"'));
		o.depends('format', 'json');
		o = s.option(form.Value, 'interval', _('Update every (s)'));
		o.datatype = 'min(60)';
		o.placeholder = '300';
		o = s.option(form.Value, 'stale_after', _('Recheck its addresses when not updated for (s)'));
		o.datatype = 'uinteger';
		o.placeholder = '21600';
		addCheckOption(s, checks, _('Recheck with'), _('Check used when the list stops updating.'));

		s = namedSection(m, 'detector', _('Detectors'),
			_('Look at the answer accepting each connection (SYN-ACK) from these ranges; when it doesn\'t look like the real server, the address is checked once and, if blocked, routed.'));
		addExitOption(s, exits);
		o = s.option(form.Flag, 'enabled', _('Enabled'));
		o.default = '1';
		addCheckOption(s, checks, _('Confirm with'));
		o = s.option(form.ListValue, 'mode', _('Mode'));
		o.value('expect', _('Expected answer: detect what differs'));
		o.value('suspect', _('Suspicious answer: detect what matches'));
		o = s.option(form.Value, 'mss', _('MSS (IPv4)'));
		o.datatype = 'uinteger';
		o = s.option(form.Value, 'mss6', _('MSS (IPv6)'));
		o.datatype = 'uinteger';
		o = s.option(form.Value, 'wscale', _('Window scale'));
		o.datatype = 'range(0,14)';
		o = s.option(form.Value, 'window', _('Window'));
		o.datatype = 'uinteger';
		o = s.option(form.Value, 'ttl', _('TTL / hop limit'));
		o.datatype = 'range(1,255)';
		o = s.option(form.DynamicList, 'range', _('Ranges'));
		o.datatype = 'or(cidr,ipaddr)';

		s = namedSection(m, 'check', _('Checks'),
			_('How the router confirms that an address is blocked: it connects itself through the normal route. "unblockd probe <address>" shows how an address answers.'));
		o = s.option(form.ListValue, 'type', _('Type'));
		o.value('tls', _('TLS: answer to a name the real server can\'t know'));
		o.value('fingerprint', _('TCP fingerprint'));
		o = s.option(form.Value, 'port', _('Port'));
		o.datatype = 'port';
		o.placeholder = '443';
		o = s.option(form.Value, 'sni', _('Name'));
		o.placeholder = 'unblock-probe.invalid';
		o.depends('type', 'tls');
		o = s.option(form.ListValue, 'blocked_if', _('Blocked when it answers with'));
		o.value('handshake', _('a handshake (certificate)'));
		o.value('alert', _('an alert'));
		o.depends('type', 'tls');
		o = s.option(form.Value, 'wscale', _('Expected window scale'));
		o.datatype = 'range(0,14)';
		o.depends('type', 'fingerprint');
		o = s.option(form.Value, 'mss', _('Expected MSS'));
		o.datatype = 'uinteger';
		o.depends('type', 'fingerprint');
		o = s.option(form.Value, 'timeout', _('Timeout (s)'));
		o.datatype = 'range(1,30)';
		o.placeholder = '3';

		s = namedSection(m, 'static', _('Fixed addresses'), _('Addresses always routed through an exit.'));
		addExitOption(s, exits);
		o = s.option(form.DynamicList, 'address', _('Addresses'));
		o.datatype = 'or(cidr,ipaddr)';

		return m.render().then(node => {
			if (!examples.length)
				return node;
			return E('div', {}, [
				node,
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Examples')),
					E('p', {}, _('Adds the sources, detectors and checks of an example (it doesn\'t enable anything nor change the interface of an exit).')),
					E('div', {}, examples.map(name => E('button', {
						'class': 'cbi-button cbi-button-action',
						'style': 'margin-right:.5em',
						'click': ui.createHandlerFn(this, () => fs.exec('/usr/libexec/unblock/example', [name])
							.then(res => {
								if (res.code)
									throw new Error(res.stderr || res.code);
								location.reload();
							})
							.catch(e => ui.addNotification(null, E('p', e.message), 'error')))
					}, name)))
				])
			]);
		});
	}
});
