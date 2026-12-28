#!/bin/sh
# A home server behind NAT, in namespaces with no way out: nat.sh <server> <test binary> <miniupnpd> <scenario>
# Scenarios: all upnp pcp none liar cgnat strict newip. Needs ip, nft and unprivileged user namespaces.
# Build the test binary with: go test -c -o nat.test .
set -eu
[ $# = 4 ] || { sed -n '2,4p' "$0"; exit 2; }
if [ -z "${NAT_LAB:-}" ]; then
	# the processes die with the namespace
	NAT_LAB=1 exec timeout 200 unshare -Urnmpf --mount-proc --kill-child sh "$(realpath "$0")" \
		"$(realpath "$1")" "$(realpath "$2")" "$(realpath "$3")" "$4"
fi
server=$1 players=$2 upnpd=$3 scenario=$4
case $scenario in all|upnp|pcp|none|liar|cgnat|strict|newip) ;; *) echo "unknown scenario $scenario"; exit 2 ;; esac

mount -t tmpfs tmpfs /run
mkdir /run/netns
ip link set lo up
# no route at all: nothing here can reach a real router
[ -z "$(ip route)" ] && [ -z "$(ip -6 route show default)" ] || { echo "not isolated"; exit 1; }
unset XDG_CONFIG_HOME
T=/run/lab
mkdir $T

in_() { ns=$1; shift; ip netns exec "$ns" "$@"; }
space() { ip netns add "$1"; in_ "$1" ip link set lo up; }
# wire <ns> <dev> <address> <ns> <dev> <address>
wire() {
	ip link add "$2" netns "$1" type veth peer name "$5" netns "$4"
	in_ "$1" ip addr add "$3" dev "$2"
	in_ "$1" ip link set "$2" up
	in_ "$4" ip addr add "$6" dev "$5"
	in_ "$4" ip link set "$5" up
}
forward() { in_ "$1" sh -c 'echo 1 >/proc/sys/net/ipv4/ip_forward'; }
# router <ns> <masquerade rule> <jump to the port rules, or empty>
router() {
	forward "$1"
	in_ "$1" nft -f - <<NFT
table inet filter {
  chain input { type filter hook input priority 0; policy accept;
    ct state established,related accept
    iifname wan drop
  }
  chain forward { type filter hook forward priority 0; policy drop;
    ct state established,related accept
    iifname lan accept
    jump miniupnpd
  }
  chain miniupnpd { }
  chain prerouting { type nat hook prerouting priority -100; $3
  }
  chain postrouting { type nat hook postrouting priority 100; jump postrouting_miniupnpd
    oifname wan $2
  }
  chain prerouting_miniupnpd { }
  chain postrouting_miniupnpd { }
}
NFT
}
# a prerouting chain cannot jump to one that does not exist yet
router_() {
	forward "$1"
	in_ "$1" nft add table inet filter
	in_ "$1" nft add chain inet filter prerouting_miniupnpd
	in_ "$1" nft add chain inet filter postrouting_miniupnpd
	in_ "$1" nft add chain inet filter miniupnpd
	router "$1" "$2" "$3"
}

space pub
forward pub
for i in 1 2 3; do
	space e$i
	wire pub pe$i 45.0.$i.1/24 e$i eth0 45.0.$i.2/24
	in_ e$i ip route add default via 45.0.$i.1
done

space home
space rtr
wire rtr lan 192.168.7.1/24 home eth0 192.168.7.2/24
in_ home ip route add default via 192.168.7.1
in_ home ip route add 224.0.0.0/4 dev eth0
case $scenario in
cgnat|strict)
	space cgn
	wire cgn lan 100.64.0.1/24 rtr wan 100.64.0.2/24
	wire pub prtr 45.0.9.1/24 cgn wan 45.0.9.2/24
	in_ rtr ip route add default via 100.64.0.1
	in_ cgn ip route add default via 45.0.9.1
	rule=masquerade
	[ "$scenario" = strict ] && rule="masquerade random"
	router_ cgn "$rule" "jump prerouting_miniupnpd" ;;
*)
	wire pub prtr 45.0.9.1/24 rtr wan 45.0.9.2/24
	in_ rtr ip route add default via 45.0.9.1 ;;
esac
jump="jump prerouting_miniupnpd"
[ "$scenario" = liar ] && jump=""
router_ rtr masquerade "$jump"

for i in 1 2; do
	space r$i
	space p$i
	wire pub pp$i 46.0.$i.1/24 r$i wan 46.0.$i.2/24
	wire r$i lan 192.168.$i.1/24 p$i eth0 192.168.$i.2/24
	in_ r$i ip route add default via 46.0.$i.1
	in_ p$i ip route add default via 192.168.$i.1
	router_ r$i masquerade "jump prerouting_miniupnpd"
done

pcp=yes upnp=yes
[ "$scenario" = upnp ] && pcp=no
[ "$scenario" = pcp ] && upnp=no
cat >$T/upnpd.conf <<CONF
ext_ifname=wan
listening_ip=lan
enable_pcp_pmp=$pcp
enable_upnp=$upnp
secure_mode=yes
uuid=d583f4bb-9b83-4ff8-b0e8-b4c4da6ce395
allow 1024-65535 192.168.7.0/24 1024-65535
deny 0-65535 0.0.0.0/0 0-65535
CONF
upnpd_start() {
	ip netns exec rtr "$upnpd" -d -f $T/upnpd.conf -P $T/upnpd.pid >>$T/upnpd.log 2>&1 &
	upnpd_pid=$!
}
[ "$scenario" = none ] || upnpd_start

# every server has a key before it starts: the list names the entries', and they take the home's by METRO_TRUST
mkdir $T/home
home_key=$(env -u XDG_CONFIG_HOME HOME=$T/home "$server" key)
list=
for i in 1 2 3; do
	mkdir $T/e$i
	list="$list${list:+, }{\"host\": \"45.0.$i.2\", \"port\": 47310, \"key\": \"$(env XDG_CONFIG_HOME=$T/e$i "$server" key)\"}"
done
echo "{\"format\": 1, \"servers\": [$list]}" >$T/servers.json
for i in 1 2 3; do
	ip netns exec e$i env TMPDIR=$T/e$i XDG_CONFIG_HOME=$T/e$i METRO_LISTEN=:47310 METRO_MESH=$T/servers.json METRO_TRUST=$home_key METRO_ROUTER=off "$server" >$T/e$i.log 2>&1 &
done
sleep 1
started=$(date +%s)
ip netns exec home env -u METRO_LISTEN -u METRO_ROUTER -u XDG_CONFIG_HOME TMPDIR=$T/home HOME=$T/home METRO_MESH=$T/servers.json "$server" >$T/home.log 2>&1 &
home_pid=$!

status() { in_ home env -u METRO_LISTEN -u XDG_CONFIG_HOME TMPDIR=$T/home HOME=$T/home "$server" status; }
field() { status | sed -n "s/^$1 //p"; }
fail() {
	echo "FAIL $scenario: $*"
	status || true
	for f in $T/home.log $T/upnpd.log $T/owner.log $T/guest.log; do echo "== $f"; tail -20 "$f" 2>/dev/null || true; done
	exit 1
}
# settle <port> <router> <cgnat> <seconds>
settle() {
	since=$(date +%s)
	until [ "$(field port 2>/dev/null) $(field router 2>/dev/null) $(field cgnat 2>/dev/null)" = "$1 $2 $3" ]; do
		[ $(($(date +%s) - since)) -lt "$4" ] || fail "status never came to port $1, router $2, cgnat $3"
		sleep 1
	done
	echo "$scenario: port $1, router $2, cgnat $3, punch $(field punch) after $(($(date +%s) - since)) s"
}
case $scenario in
all|upnp|pcp|newip) want="open mapped no" expect=direct ;;
none) want="closed none unknown" expect=direct ;;
liar) want="closed mapped no" expect=direct ;;
cgnat) want="closed refused yes" expect=direct ;;
strict) want="closed refused yes" expect=moved ;;
esac
# shellcheck disable=SC2086
settle $want 60
if [ "$scenario" = strict ]; then
	since=$(date +%s)
	until [ "$(field punch)" = no ]; do
		[ $(($(date +%s) - since)) -lt 30 ] || fail "punch is not no"
		sleep 1
	done
	echo "$scenario: punch no"
fi
port=$(cat $T/home/.config/metro-server/port)
[ "$port" -ge 20000 ] && [ "$port" -le 60000 ] || fail "drawn port $port"

# match <public address of the home router> <notice>
match() {
	# a closed server's owner is someone at home: from outside, an empty room cannot be punched into
	case $want in
	open*) owner=p1 at=$1:$port ;;
	*) owner=home at=192.168.7.2:$port ;;
	esac
	play="$players -test.run ^TestNatPlayer$ -test.v -test.timeout 90s -nat-entry 45.0.1.2:47310 -nat-notice $2 -nat-expect $expect"
	# shellcheck disable=SC2086
	in_ $owner $play -nat-role owner -nat-server "$at" >$T/owner.log 2>&1 &
	owner_pid=$!
	sleep 1
	# shellcheck disable=SC2086
	in_ p2 $play -nat-role guest -nat-server 45.0.1.2:47310 >$T/guest.log 2>&1 || fail "the guest"
	wait $owner_pid || fail "the owner"
	echo "$scenario: match $expect, 100 DATA each way"
}
match 45.0.9.2 first

if [ "$scenario" = newip ]; then
	in_ pub ip addr add 45.0.10.1/24 dev prtr
	in_ rtr ip addr flush dev wan
	in_ rtr ip addr add 45.0.10.2/24 dev wan
	in_ rtr ip route add default via 45.0.10.1
	in_ pub ip addr del 45.0.9.1/24 dev prtr
	kill $upnpd_pid
	wait $upnpd_pid || true
	in_ rtr nft flush chain inet filter prerouting_miniupnpd
	upnpd_start
	changed=$(date +%s)
	# the old answer goes first
	until [ "$(field port)" != open ]; do
		[ $(($(date +%s) - changed)) -lt 80 ] || fail "still open after the address changed"
		sleep 1
	done
	settle open mapped no $((90 - ($(date +%s) - changed)))
	echo "$scenario: open again $(($(date +%s) - changed)) s after the address changed"
	match 45.0.10.2 second
fi

# nothing that names a player, a room or an address
code=$(sed -n 's/.*code=\([A-Z0-9]*\).*/\1/p' $T/owner.log | head -1)
[ -n "$code" ] || fail "no code to look for"
status >$T/status.txt
if grep -E "([0-9]{1,3}\.){3}[0-9]{1,3}|$code" $T/home.log $T/status.txt $T/e?.log; then fail "an address or a code in a log"; fi

kill -TERM $home_pid
wait $home_pid || fail "the server did not exit with 0"
case $scenario in
all|upnp|pcp)
	! in_ rtr nft list chain inet filter prerouting_miniupnpd | grep -q dnat || fail "the rule is still in the router" ;;
esac
echo "PASS $scenario in $(($(date +%s) - started)) s"
