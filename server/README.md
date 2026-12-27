# metro-server

The Network mode's server: matchmaking and UDP relay between players ([PROTOCOL.md](PROTOCOL.md)).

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
| `OTEL_EXPORTER_OTLP_ENDPOINT` | empty (off) | `http://host:4318` of an OpenTelemetry collector |

Without compose the program reads the same ones, except that `METRO_LISTEN` (default `:47310`)
takes the place of `METRO_PORT`.

## Metrics

With `OTEL_EXPORTER_OTLP_ENDPOINT` set, counts are sent every 15 s by OTLP over HTTP (JSON), without
authentication. [grafana/metro-server.json](grafana/metro-server.json) is a dashboard for them.

## Limits and privacy

The per-address and per-session limits are in [PROTOCOL.md](PROTOCOL.md#limits). The server ends
itself if its loop stalls for 30 s, and compose starts it again.

Whoever runs a server sees the IP address of everyone who connects to it, and can read or change what
passes through: there is no encryption. The log, `status` and the metrics hold counts only, never an
address, room code, token, room id or notice.
