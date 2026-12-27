# metro-server

The Network mode's server: matchmaking and UDP relay between players ([PROTOCOL.md](PROTOCOL.md)).

By default the server joins the **server mesh**: it finds other servers and shares public rooms with
them. Read [MESH.md](MESH.md) before opening yours to the internet; `METRO_MESH=off` keeps it alone.

## Start

    docker compose up -d

Nothing needs editing. To let players outside your home reach it, forward **UDP 47310** on your
router to this machine.

    docker compose exec metro-server /metro-server status   # "ok" and the counts
    docker compose logs metro-server                        # a line a minute, when something changed
    docker compose down

## Variables

Set them in the shell or in a `.env` file next to `compose.yml`.

| Variable | Default | |
|---|---|---|
| `METRO_PORT` | `47310` | UDP port, inside and outside the container |
| `METRO_MAX_ROOMS` | `100` | 1 to 500 |
| `METRO_MAX_KBPS` | `16000` | outgoing kilobits/s; above it, new rooms are refused and matches are not cut |
| `METRO_MESH` | the project's list | the server list, or `off`: see [MESH.md](MESH.md) |
| `OTEL_EXPORTER_OTLP_ENDPOINT` | empty (off) | `http://host:4318` of an OpenTelemetry collector |

Without compose the program reads the same ones, except that `METRO_LISTEN` (default `:47310`)
takes the place of `METRO_PORT`.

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
