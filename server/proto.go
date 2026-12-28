// The MTRS protocol, version 1: the packet layout. PROTOCOL.md is the reference.
package main

import (
	"bytes"
	"crypto/ed25519"
	"encoding/binary"
	"net/netip"
	"strings"
)

const (
	protoVersion = 1
	headerLen    = 24
	keyLen       = 16
	maxData      = 512
	maxPacket    = headerLen + maxData // the largest packet a client sends
	maxNotice    = 64
	pageRooms    = 14
	addrLen      = 6
	maxRoomsPkt  = headerLen + 4 + pageRooms*(8+addrLen+1+maxNotice) // ROOMS, the longest packet

	maxServers    = 64 // in SERVERLIST and PEERS
	announceRooms = 14
	signedLen     = 4 + 1 + ed25519.SignatureSize // number, count and signature
	ticketLen     = 8
	movedOwnerLen = addrLen + ticketLen
	refMin        = 2           // a room reference: 0 + id, or 1 + code
	refMax        = 1 + maxCode // the longest one
	checkLen      = 4 + 1 + addrLen + keyLen + ed25519.SignatureSize
	introMin      = 4 + addrLen + ticketLen + refMin + ed25519.SignatureSize
	meetMin       = addrLen + ticketLen + refMin
	meshContext   = "MTRS mesh 1"
	peerLen       = keyLen + ed25519.PublicKeySize + 2 + ed25519.SignatureSize // cookie, key, version
	peerOKLen     = ed25519.PublicKeySize + addrLen + 2                        // key, address, version

	codeAlphabet = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"
	codeLen      = 6
	maxCode      = 12

	optPrivate = 1 // HOST
	optID      = 2 // HOST: the id wanted comes before the notice

	annClosed = 1 // ANNOUNCE: "I was checked and nobody can reach me"

	checkAsk, checkKnock byte = 0, 1 // CHECK step: ask this one; knock on this address
)

const (
	kindHello byte = 0x01
	kindOpen  byte = 0x02
	kindPing  byte = 0x03
	kindList  byte = 0x04
	kindHost  byte = 0x05
	kindEnter byte = 0x06
	kindKick  byte = 0x07
	kindLeave byte = 0x08
	kindData  byte = 0x10

	kindServers byte = 0x09
	kindMeet    byte = 0x0a

	kindPeer     byte = 0x20 // between servers: 0x20 to 0x23
	kindPeerOK   byte = 0x21
	kindAnnounce byte = 0x22
	kindPeers    byte = 0x23
	kindCheck    byte = 0x24
	kindIntro    byte = 0x25
	kindKnock    byte = 0x26 // from a server to anyone

	kindChallenge byte = 0x81
	kindWelcome   byte = 0x82
	kindVersion   byte = 0x83
	kindRooms     byte = 0x84
	kindState     byte = 0x85
	kindError     byte = 0x86

	kindServerList byte = 0x87
	kindMoved      byte = 0x88
)

const (
	roleNone, roleOwner, roleGuest byte = 0, 1, 2
)

const ( // STATE reason
	whyNone byte = iota
	whyYouLeft
	whyPeerLeft
	whyPeerLost
	whyKicked
)

const ( // ERROR reason
	errInRoom byte = iota + 1
	errNoRoom
	errBusy
	errFull
	errYourAddress
	errBadCodes
	errEdition
)

var magic = [4]byte{'M', 'T', 'R', 'S'}

// sizes are the smallest and largest payload of each type.
var sizes = map[byte][2]int{
	kindHello: {16, 16}, kindOpen: {17, 17}, kindPing: {0, 0}, kindList: {1, 1},
	kindHost: {2, 1 + ticketLen + maxNotice}, kindEnter: {2, 1 + maxCode}, kindKick: {2, 2}, kindLeave: {8, 8},
	kindData:      {1, maxData},
	kindChallenge: {16, 16}, kindWelcome: {16, 16}, kindVersion: {2, 2},
	kindRooms: {4, maxRoomsPkt - headerLen}, kindState: {16, 16 + maxCode + maxNotice}, kindError: {2, 2},
	kindServers: {0, 0}, kindServerList: {1, 1 + maxServers*addrLen}, kindMoved: {addrLen, movedOwnerLen},
	kindPeer: {peerLen, peerLen}, kindPeerOK: {peerOKLen, peerOKLen},
	kindAnnounce: {signedLen + 1, signedLen + 1 + announceRooms*(8+2+maxNotice)}, kindPeers: {signedLen, signedLen + maxServers*addrLen},
	kindMeet: {meetMin, meetMin - refMin + refMax}, kindCheck: {checkLen, checkLen},
	kindIntro: {introMin, introMin - refMin + refMax}, kindKnock: {0, 0},
}

// validRef checks a room reference, in ENTER, MEET and INTRO: 0 + room id, or 1 + code.
func validRef(b []byte) bool {
	if len(b) < refMin || len(b) > refMax {
		return false
	}
	switch b[0] {
	case 0:
		return len(b) == 9
	case 1:
		for _, c := range b[1:] {
			if strings.IndexByte(codeAlphabet, c) < 0 {
				return false
			}
		}
		return true
	}
	return false
}

// parse checks a whole datagram. It has no side effects; key and body point into p.
func parse(p []byte) (kind byte, key, body []byte, ok bool) {
	if len(p) < headerLen || [4]byte(p[:4]) != magic || p[4] != protoVersion {
		return
	}
	kind = p[5]
	n := len(p) - headerLen
	size, known := sizes[kind]
	if !known || n < size[0] || n > size[1] || int(binary.LittleEndian.Uint16(p[6:])) != n {
		return
	}
	body = p[headerLen:]
	switch kind {
	case kindHost:
		if body[0]&^(optPrivate|optID) != 0 {
			return
		}
		if body[0]&optID == 0 && n > 1+maxNotice || body[0]&optID != 0 && n < 1+ticketLen+1 {
			return
		}
		ok = true
	case kindEnter:
		ok = validRef(body)
	case kindMeet:
		ok = validRef(body[addrLen+ticketLen:])
	case kindIntro:
		ok = validRef(body[4+addrLen+ticketLen : n-ed25519.SignatureSize])
	case kindMoved:
		ok = n == addrLen || n == movedOwnerLen
	case kindCheck:
		ok = body[4] == checkAsk || body[4] == checkKnock
	default:
		ok = true
	}
	if !ok {
		return 0, nil, nil, false
	}
	return kind, p[8:headerLen], body, true
}

func packet(kind byte, key, body []byte) []byte {
	p := make([]byte, headerLen+len(body))
	copy(p, magic[:])
	p[4], p[5] = protoVersion, kind
	binary.LittleEndian.PutUint16(p[6:], uint16(len(body)))
	copy(p[8:headerLen], key) // nil: zeros
	copy(p[headerLen:], body)
	return p
}

type stateInfo struct {
	number       uint16
	role, reason byte
	slot         uint16
	id           [8]byte
	code         string
	notice       []byte
}

func (s stateInfo) body() []byte {
	b := binary.LittleEndian.AppendUint16(nil, s.number)
	b = append(b, s.role, s.reason)
	b = binary.LittleEndian.AppendUint16(b, s.slot)
	b = append(b, s.id[:]...)
	b = append(append(b, byte(len(s.code))), s.code...)
	return append(append(b, byte(len(s.notice))), s.notice...)
}

type listing struct {
	id     [8]byte
	addr   netip.AddrPort // of the room's server; zero: this one
	notice []byte
}

func roomsBody(page byte, total uint16, rooms []listing) []byte {
	b := binary.LittleEndian.AppendUint16([]byte{page}, total)
	b = append(b, byte(len(rooms)))
	for _, r := range rooms {
		b = appendAddr(append(b, r.id[:]...), r.addr)
		b = append(append(b, byte(len(r.notice))), r.notice...)
	}
	return b
}

// appendAddr writes IPv4 and port; anything else is six zeros.
func appendAddr(b []byte, a netip.AddrPort) []byte {
	var ip [4]byte
	if a.Addr().Is4() {
		ip = a.Addr().As4()
	}
	return binary.LittleEndian.AppendUint16(append(b, ip[:]...), a.Port())
}

func readAddr(b []byte) netip.AddrPort {
	return netip.AddrPortFrom(netip.AddrFrom4([4]byte(b)), binary.LittleEndian.Uint16(b[4:]))
}

// remote is a room as one server announces it to another.
type remote struct {
	id      [8]byte
	edition byte
	notice  []byte
}

// announceList is the options, count and rooms of an ANNOUNCE.
func announceList(closed bool, rooms []remote) []byte {
	var opts byte
	if closed {
		opts = annClosed
	}
	return append([]byte{opts}, roomList(rooms)...)
}

// roomList is the count and rooms of an ANNOUNCE.
func roomList(rooms []remote) []byte {
	b := []byte{byte(len(rooms))}
	for _, r := range rooms {
		b = append(append(b, r.id[:]...), r.edition, byte(len(r.notice)))
		b = append(b, r.notice...)
	}
	return b
}

// readRooms reads what roomList writes, refusing anything that does not add up.
func readRooms(b []byte) (rooms []remote, ok bool) {
	if len(b) < 1 || int(b[0]) > announceRooms {
		return nil, false
	}
	n, b := int(b[0]), b[1:]
	for range n {
		if len(b) < 10 || b[9] < 1 || b[9] > maxNotice || len(b) < 10+int(b[9]) {
			return nil, false
		}
		end := 10 + int(b[9])
		rooms = append(rooms, remote{[8]byte(b), b[8], b[10:end]})
		b = b[end:]
	}
	return rooms, len(b) == 0
}

// serverList is the count and addresses of a PEERS or a SERVERLIST.
func serverList(addrs []netip.AddrPort) []byte {
	b := []byte{byte(len(addrs))}
	for _, a := range addrs {
		b = appendAddr(b, a)
	}
	return b
}

func readServers(b []byte) (addrs []netip.AddrPort, ok bool) {
	if len(b) < 1 || int(b[0]) > maxServers || len(b) != 1+int(b[0])*addrLen {
		return nil, false
	}
	for i := 1; i < len(b); i += addrLen {
		addrs = append(addrs, readAddr(b[i:]))
	}
	return addrs, true
}

// The signature covers the receiver's key, so a packet cannot be passed on to a third server.
func signedBytes(to, p []byte) []byte {
	return append(append([]byte(meshContext), to...), p...)
}

// signedPacket builds an ANNOUNCE or PEERS for the server whose public key is to.
func signedPacket(kind byte, nonce []byte, number uint32, list []byte, priv ed25519.PrivateKey, to []byte) []byte {
	return sign(kind, nonce, append(binary.LittleEndian.AppendUint32(nil, number), list...), priv, to)
}

// peerPacket builds a PEER: the dialer's key and version, signed, with zeros for the receiver's key.
func peerPacket(nonce, cookie []byte, priv ed25519.PrivateKey, version uint16) []byte {
	body := append(bytes.Clone(cookie), priv.Public().(ed25519.PublicKey)...)
	return sign(kindPeer, nonce, binary.LittleEndian.AppendUint16(body, version), priv, noKey[:])
}

// sign makes a packet whose payload ends with the signature over the rest of it.
func sign(kind byte, nonce, body []byte, priv ed25519.PrivateKey, to []byte) []byte {
	p := packet(kind, nonce, append(body, make([]byte, ed25519.SignatureSize)...))
	n := len(p) - ed25519.SignatureSize
	copy(p[n:], ed25519.Sign(priv, signedBytes(to, p[:n])))
	return p
}

func verifySigned(p []byte, from ed25519.PublicKey, to []byte) bool {
	n := len(p) - ed25519.SignatureSize
	return ed25519.Verify(from, signedBytes(to, p[:n]), p[n:])
}
