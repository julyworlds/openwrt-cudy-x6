'use strict';
'require view';
'require poll';
'require dom';
'require fs';
'require uci';

/* "5 min ago" style durations from Unix seconds. */
function duration(seconds) {
	seconds = Math.max(0, Math.round(seconds));
	if (seconds < 60)
		return _('%d s').format(seconds);
	if (seconds < 3600)
		return _('%d min').format(Math.round(seconds / 60));
	if (seconds < 86400)
		return _('%d h').format(Math.round(seconds / 3600));
	return _('%d days').format(Math.round(seconds / 86400));
}

function ago(ts, now) {
	return ts ? _('%s ago').format(duration(now - ts)) : _('never');
}

function until(ts, now) {
	return ts > now ? _('in %s').format(duration(ts - now)) : _('now');
}

/* What keeps the service from doing anything, worst first. */
function problems(enabled, exits, status) {
	const out = [];

	if (!enabled)
		out.push(_('Unblock is disabled.'));
	if (!exits.length)
		out.push(_('No exit is configured: choose in the settings the interface (a VPN, another line) through which blocked addresses are routed.'));
	if (enabled && exits.length && !status)
		out.push(_('The service is not running (see the system log).'));
	return out;
}

function sourceRows(status, now) {
	return ((status && status.sources) || []).map(s => [
		s.id,
		s.exit,
		String(s.addresses),
		s.stale ? _('%s (not updating: rechecking its addresses)').format(s.status) : s.status,
		ago(s.last_ok, now),
		ago(s.last_try, now)
	]);
}

function routedRows(status, now) {
	return ((status && status.routed) || [])
		.slice()
		.sort((a, b) => b.since - a.since)
		.map(r => [r.ip, r.detector, r.exit, ago(r.since, now), until(r.next_check, now)]);
}

function table(headers, rows, empty) {
	return E('table', { 'class': 'table cbi-section-table' }, [
		E('tr', { 'class': 'tr table-titles' }, headers.map(h => E('th', { 'class': 'th' }, h)))
	].concat(rows.length ? rows.map(r => E('tr', { 'class': 'tr cbi-rowstyle-1' }, r.map((c, i) =>
		E('td', { 'class': 'td', 'data-title': headers[i] }, c))))
		: [E('tr', { 'class': 'tr placeholder' }, E('td', { 'class': 'td', 'colspan': headers.length }, E('em', {}, empty)))]));
}

function section(title, description, content) {
	return E('div', { 'class': 'cbi-section' }, [
		E('h3', {}, title),
		description ? E('div', { 'class': 'cbi-section-descr' }, description) : '',
		content
	]);
}

function parse(text) {
	try {
		return text ? JSON.parse(text) : null;
	} catch (e) {
		return null;
	}
}

return view.extend({
	load() {
		return Promise.all([
			L.resolveDefault(fs.read('/var/run/unblock/status.json'), ''),
			uci.load('unblock')
		]);
	},

	renderContent(text) {
		const status = parse(text);
		const now = Math.floor(Date.now() / 1000);
		const enabled = uci.get('unblock', 'globals', 'enabled') == '1';
		const exits = uci.sections('unblock', 'exit').filter(s => s.interface);
		const warnings = problems(enabled, exits, status);

		return E('div', {}, [
			warnings.length ? E('div', { 'class': 'alert-message warning' },
				warnings.map(w => E('p', {}, w))) : '',
			section(_('Lists'), _('Addresses published as blocked, routed through their exit.'),
				table([_('List'), _('Exit'), _('Addresses'), _('Status'), _('Last update'), _('Last try')],
					sourceRows(status, now), _('No list configured.'))),
			section(_('Detected'),
				status ? _('Addresses whose answer didn\'t come from the real server and that a check confirmed as blocked. Probes made: %d, waiting: %d.').format(status.probes, status.pending)
					: _('Addresses whose answer didn\'t come from the real server and that a check confirmed as blocked.'),
				table([_('Address'), _('Detector'), _('Exit'), _('Routed'), _('Next check')],
					routedRows(status, now), _('No address detected.')))
		]);
	},

	render(data) {
		const container = E('div', {}, this.renderContent(data[0]));

		poll.add(() => L.resolveDefault(fs.read('/var/run/unblock/status.json'), '')
			.then(text => dom.content(container, this.renderContent(text))), 10);

		return E('div', {}, [
			E('h2', {}, _('Unblock')),
			E('div', { 'class': 'cbi-map-descr' },
				_('Addresses your ISP blocks, routed through another exit: from lists and from detected answers that don\'t come from the real server.')),
			container
		]);
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
