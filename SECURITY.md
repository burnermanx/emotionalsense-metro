# Security

## Reporting a problem

Report it in private: in the repository's **Security** tab, choose
[Report a vulnerability](https://github.com/burnermanx/emotionalsense-metro/security/advisories/new).
Do not open a public issue with the details.

## What is covered

Only the latest release. The Network mode and its server are not in a release yet: 0.2.0 has neither.

## Known limits

- **Nothing is encrypted.** Whoever is on the path between two players can read and change a match.
- Whoever runs a server sees the IP address of everyone who connects to it, and can read and alter the matches on it.

More in [docs/network.md](docs/network.md#known-limits).

## If a server's key leaks

The key is the file `key` of the server ([server/README.md](server/README.md#keep-a-copy-of-the-key)).

**What it allows.** Whoever has it can present itself to the linked servers as your server. There is one server
per key, and the last one to prove it takes the place of the other, so yours loses its place. The other one can
advertise rooms under your codes, and it sees the IP address of the players who reach it, and can read and alter
their matches. A game that uses a server list only talks to the addresses of that list, so it is not sent to
another address; a game with an own server follows that server to its neighbours.

The key signs what servers say to each other. It encrypts nothing, so it opens no past match. Players have nothing
to do.

**What to do.**

1. Ask for your entry to be taken out of `server/servers.json` (an issue or a pull request). **Until that is
   merged, the old key stays approved.** A server reads the list again every 30 minutes, so the old key can be
   accepted for up to 30 minutes after that; one that cannot fetch the list keeps the last copy it has, or, after
   a restart, the copy built into the program, which may still hold the old key.
2. Stop the server and draw another key. With Docker, `docker compose down -v` (it deletes the key), then
   `docker compose up -d`. Without Docker, stop it and delete the file `key`. See the new public key with
   `metro-server key` (`docker compose exec metro-server /metro-server key`).
3. The new key has to pass the entry test again ([server/MESH.md](server/MESH.md#getting-on-the-projects-list)).
4. Whoever has the old key in `METRO_TRUST` or in a list of their own replaces it and restarts.
5. If you know the IP address of whoever copied it, add it to `METRO_BLOCK` and restart.
6. Treat the machine as broken into: the key file is readable only by the server's user.

The new key also changes the first 4 characters of your rooms' codes.

## What was tested

On the Network's code, before this document:

- Fuzzing, with no crash: the game's packet reader 2 h (67.8 million runs), session reader 30 min (8.7 million) and
  server list reader 30 min (68.6 million); the server's mesh reader 2 h (12.6 million) and packet, router and
  server list readers 30 min each; the game's network file as a whole 30 min (4.2 million, Clazziquai Edition only).
- Tests of a hostile rival (9 matches against a build with AddressSanitizer), of a hostile server and of a hostile
  mesh neighbour; floods and forged source addresses.
- 100 matches at once on one server: 1,440,000 packets, none lost.

What has **not** been tested is in one list: [docs/network.md](docs/network.md#what-has-not-been-tested).
