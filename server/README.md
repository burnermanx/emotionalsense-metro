# metro-server

The Network mode's server: matchmaking and UDP relay between players ([PROTOCOL.md](PROTOCOL.md)).

By default the server joins the **server mesh**: it finds other servers and shares public rooms with
them. Read [MESH.md](MESH.md) before opening yours to the internet; `METRO_MESH=off` keeps it alone.

## Start

    docker compose up -d

Nothing needs editing: the server asks your home router to open its port and the other servers check
from outside whether it worked. See [At home](#at-home).

    docker compose exec metro-server /metro-server status   # "ok" and the counts
    docker compose exec metro-server /metro-server key      # this server's public key
    docker compose exec metro-server /metro-server check <host:port> <key>   # tests another server: MESH.md
    docker compose logs metro-server                        # a line a minute, when something changed
    docker compose down

The server's key is what the mesh knows it by: another server takes it only if the key is in the server
list or in that server's `METRO_TRUST`. It is kept in the `state` volume. **`docker compose down -v`
deletes the key**, and the new one has to be approved again.

## Update

Get the new source, then, in its `server` folder:

    docker compose up -d

The image is built again and the key stays in the volume.

## Keep a copy of the key

    docker compose cp metro-server:/state/metro-server/key - > metro-server-key.tar

Whoever has this file can pose as your server ([SECURITY.md](../SECURITY.md)): keep it private. To put it back,
on a new machine or after `down -v`, start the server once, stop it and copy the file over the new key:

    docker compose up -d
    docker compose stop
    docker compose cp - metro-server:/state/metro-server < metro-server-key.tar
    docker compose start

Without Docker, the key is the file `key` ([Variables](#variables) says where): copy it, and put it back with the
server stopped.

## A friend on your server

Both players set **Own server**, in the Network tab of the game's options, to your server's address, then choose
**Online** ([docs/network.md](../docs/network.md)). It is the IPv4 address and the port, such as
`203.0.113.7:47310`: no host names and no IPv6. From outside your home, use your public IP address, and the UDP
port has to reach your server ([At home](#at-home)). On your own network, use the server's local address.

## Variables

Set them in the shell or in a `.env` file next to `compose.yml`.

| Variable | Default | |
|---|---|---|
| `METRO_PORT` | `47310` | UDP port of the server |
| `METRO_MAX_ROOMS` | `100` | 1 to 500 |
| `METRO_MAX_KBPS` | `16000` | outgoing kilobits/s; above it, new rooms are refused and matches are not cut |
| `METRO_MESH` | the project's list | the server list, or `off`: see [MESH.md](MESH.md) |
| `METRO_TRUST` | empty | public keys (64 hex), separated by commas: servers this one accepts besides the list's |
| `METRO_BLOCK` | empty | IPs or CIDRs, separated by commas: players and servers nothing is answered to; read at start |
| `METRO_ROUTER` | empty | `off`: never talk to the router |
| `OTEL_EXPORTER_OTLP_ENDPOINT` | empty (off) | `http://host:4318` of an OpenTelemetry collector |

Without compose the program reads the same ones, except that `METRO_LISTEN` takes the place of
`METRO_PORT`. Left unset, the server draws a port between 20000 and 60000 the first time and keeps it
in `metro-server/port` in the user's configuration folder (`~/.config` on Linux, `%AppData%` on
Windows); delete that file to draw another. Its key is `key` in the same folder (`metro-server key` shows
the public part); a damaged one stops the server rather than being replaced.

## At home

At start the server asks the router for a rule for its UDP port (PCP, NAT-PMP or UPnP), keeps it
renewed and removes it when it stops. It only asks your own network's gateway, and only for itself.

**Where it works.** On Linux, with the compose file or the program. On Windows and Mac, run the program
rather than the container: Docker there runs in a virtual machine that hides the router. On a Mac the
program does not open the port: do it by hand. The compose file uses the machine's network
(`network_mode: host`), which isolates the container less than a network of its own.

`status` and the log say how it went:

| `status` | Values | Meaning |
|---|---|---|
| `port` | `open`, `closed`, `unknown` | whether another server reached this one from outside; `unknown` when there are not enough servers to check |
| `router` | `mapped`, `refused`, `none`, `direct`, `off` | the router accepted the rule, refused it, none answered, the machine already has a public address, or `METRO_ROUTER=off` |
| `cgnat` | `yes`, `no`, `unknown` | your provider puts your connection behind a router of its own |
| `punch` | `yes`, `no`, `unknown` | whether players can still get in through a closed port (hole punching) |

**`closed` and no CGNAT:** in the router, forward that UDP port (the log names it) to this machine,
allow it in this machine's firewall, and restart the server.

**CGNAT:** opening a port on your router does not help. Ask the provider for a public IP address.

A closed server still works: players try to reach it by hole punching, and where that fails the room
moves to a server of the project's list before the song. A closed server is not shown to other servers'
players as one to connect to.

## Metrics

With `OTEL_EXPORTER_OTLP_ENDPOINT` set, counts are sent every 15 s by OTLP over HTTP (JSON), without
authentication. [grafana/metro-server.json](grafana/metro-server.json) is a dashboard for them.

## Load

Measured with the image and the limits of `compose.yml`, over loopback (the server's own cost, not a
network's), on an AMD Ryzen 7 5800X3D. Each player sends 60 packets of 100 bytes a second.

| | CPU (of one core) | Memory (peak) | Bandwidth each way, with headers | Lost |
|---|---|---|---|---|
| Idle | 0.1 to 0.3% | 5 MiB (15 MiB) | 0 | |
| 4 matches, 10 s | 0.4% | 8 MiB (15 MiB) | 0.58 Mbit/s | 0 |
| 100 matches, 120 s | 4.3% | 8 MiB (15 MiB) | 14.7 Mbit/s | 0 of 1440000 |

To measure any number of matches:

    go test -run '^TestLoad$' -v -target 127.0.0.1:47310 -matches 100 -seconds 120 .

## Limits and privacy

The per-address and per-session limits are in [PROTOCOL.md](PROTOCOL.md#limits). The server ends
itself if its loop stalls for 30 s, and compose starts it again.

Whoever runs a server sees the IP address of everyone who connects to it, and can read or change what
passes through: there is no encryption. The log, `status` and the metrics hold counts only, never an
address, room code, token, room id or notice.
