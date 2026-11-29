#!/usr/bin/ucode
// SPDX-License-Identifier: GPL-2.0-only
//
// unblock profiles: a configuration file in the format of /etc/config/unblock.
//
//   profile export           print the current configuration
//   profile import <file>    each section of the file replaces the section of
//                            the same name (the others are kept)

import { cursor } from 'uci';
import { mkdtemp, writefile, readfile, unlink, rmdir, stdout, stderr } from 'fs';

// The tests point these to temporary directories.
const CONFDIR = getenv('UNBLOCK_CONFDIR') || '/etc/config';
const SAVEDIR = getenv('UNBLOCK_SAVEDIR');

const TYPES = { globals: true, exit: true, source: true, detector: true, check: true, static: true };

function fail(msg) {
	stderr.write(msg + '\n');
	exit(1);
}

function valid_name(name) {
	return match(name, /^[A-Za-z0-9_]{1,24}$/) != null;
}

function cmd_export() {
	const text = readfile(CONFDIR + '/unblock');

	if (text == null)
		fail('no unblock configuration');
	stdout.write(text);
}

function cmd_import(file) {
	const text = readfile(file);

	if (text == null)
		fail(`can't read ${file}`);

	// parse the file on its own, as the "unblock" package of a temporary directory
	const dir = mkdtemp('/tmp/unblock-profile-XXXXXX');
	writefile(dir + '/unblock', text);
	const src = cursor(dir);
	const loaded = src.load('unblock');
	const sections = [];

	src.foreach('unblock', null, s => { push(sections, s); });
	unlink(dir + '/unblock');
	rmdir(dir);
	if (!loaded || !length(sections))
		fail('not an unblock profile: no sections');

	for (let s in sections) {
		if (!TYPES[s['.type']])
			fail(`not an unblock profile: section type "${s['.type']}"`);
		if (!valid_name(s['.name']))
			fail(`bad section name "${s['.name']}" (letters, digits and "_", 24 at most)`);
	}

	const dst = SAVEDIR ? cursor(CONFDIR, SAVEDIR) : cursor(CONFDIR);
	dst.load('unblock');
	for (let s in sections) {
		dst.delete('unblock', s['.name']);
		dst.set('unblock', s['.name'], s['.type']);
		for (let key in s)
			if (substr(key, 0, 1) != '.')
				dst.set('unblock', s['.name'], key, s[key]);
	}
	if (!dst.save('unblock') || !dst.commit('unblock'))
		fail('failed to save the configuration');
	print(`${length(sections)} section(s) imported\n`);
}

if (ARGV[0] == 'export')
	cmd_export();
else if (ARGV[0] == 'import' && ARGV[1])
	cmd_import(ARGV[1]);
else
	fail('usage: profile export | import <file>');
