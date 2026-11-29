# unblock

Routes the addresses an ISP blocks through another exit (a VPN, another
line), so that blocking a shared address (a CDN serving thousands of sites)
doesn't take the unrelated sites down. Nothing is configured by default: each
case adds its exits, lists, detectors and checks to `/etc/config/unblock`.

## How addresses are added and removed

- **Lists** (`source`): downloaded every `interval` seconds (only parsed when
  they changed); their addresses replace the set of the source. Addresses the
  list stops giving are released at the next update.
- **Detection** (`detector`): the kernel looks at the answer accepting each
  connection (SYN-ACK) from the watched `range`s. If it doesn't look like the
  real server (TCP options), the address is logged once and `unblockd` probes
  it with the detector's `check`; only a confirmed block routes it.
- **Rechecks**: routed addresses are probed again, one at a time (at most one
  probe every `recheck_spacing` seconds), first after `recheck_initial`
  seconds, then twice as long each time they are still blocked, up to
  `recheck_max`. Not blocked anymore: direct again. The addresses of a list
  that hasn't updated for `stale_after` seconds are rechecked the same way.

Connections already open keep their route; only new ones change. While an
exit is down, its connections take the normal route.

## Configuration

```
config globals 'globals'
	option enabled '1'

config exit 'vpn'                 # any network interface
	option interface 'vpnNoInternet'

config source 'name'
	option exit 'vpn'
	option url 'https://example.org/list.json'
	option format 'json'          # json | lines (one address or range per line)
	option items 'data'           # json: path of the array of items
	option ip 'ip'                # json: path of the address in an item
	option condition 'stateChanges[-1].state'  # optional
	option condition_value 'true'
	option interval '300'
	option stale_after '21600'
	option check 'tls'            # optional: rechecks when the list is stale

config detector 'name'
	option exit 'vpn'
	option check 'tls'
	option mode 'expect'          # expect: these values, suspect: alert on them
	option mss '1400'             # IPv4 MSS (mss6 for IPv6)
	option wscale '13'
	option window '65535'
	option ttl ''
	list range '104.16.0.0/13'

config check 'tls'
	option type 'tls'             # tls | fingerprint
	option port '443'
	option sni 'unblock-probe.invalid'
	option blocked_if 'handshake' # handshake | alert
	option timeout '3'
	# fingerprint: option wscale / option mss (as unblockd probe reports)

config static 'name'              # addresses always routed
	option exit 'vpn'
	list address '203.0.113.0/24'
```

JSON paths are dot separated keys with array positions: `[0]`, `[-1]` (the
last element), `[*]` (any); an empty path is the item itself.

`unblockd probe <ip>` shows how an address answers (first byte of the answer
to the ClientHello, window scale and MSS) to write detectors and checks;
`unblockd extract json <items> <ip> [<condition> <value>] < file` shows what a
source would load.

Profiles: `/usr/libexec/unblock/profile export` prints the configuration and
`/usr/libexec/unblock/profile import <file>` adds one (each section replaces
the section of the same name); the settings page has both.
