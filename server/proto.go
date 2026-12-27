// The MTRS protocol, version 1: the packet layout. PROTOCOL.md is the reference.
package main

import (
	"encoding/binary"
	"strings"
)

const (
	protoVersion = 1
	headerLen    = 24
	keyLen       = 16
	maxData      = 512
	maxPacket    = headerLen + maxData // the largest packet a client sends
	maxNotice    = 64
	pageRooms    = 16
	maxRoomsPkt  = headerLen + 4 + pageRooms*(8+1+maxNotice) // ROOMS, the only one above maxPacket

	codeAlphabet = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"
	codeLen      = 6
	maxCode      = 12

	optPrivate = 1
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

	kindChallenge byte = 0x81
	kindWelcome   byte = 0x82
	kindVersion   byte = 0x83
	kindRooms     byte = 0x84
	kindState     byte = 0x85
	kindError     byte = 0x86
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
	kindHost: {2, 1 + maxNotice}, kindEnter: {2, 1 + maxCode}, kindKick: {2, 2}, kindLeave: {8, 8},
	kindData:      {1, maxData},
	kindChallenge: {16, 16}, kindWelcome: {16, 16}, kindVersion: {2, 2},
	kindRooms: {4, maxRoomsPkt - headerLen}, kindState: {16, 16 + maxCode + maxNotice}, kindError: {2, 2},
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
		if body[0]&^optPrivate != 0 {
			return
		}
	case kindEnter:
		switch body[0] {
		case 0: // by room id
			if n != 9 {
				return
			}
		case 1: // by code
			for _, c := range body[1:] {
				if strings.IndexByte(codeAlphabet, c) < 0 {
					return
				}
			}
		default:
			return
		}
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
	notice []byte
}

func roomsBody(page byte, total uint16, rooms []listing) []byte {
	b := binary.LittleEndian.AppendUint16([]byte{page}, total)
	b = append(b, byte(len(rooms)))
	for _, r := range rooms {
		b = append(append(append(b, r.id[:]...), byte(len(r.notice))), r.notice...)
	}
	return b
}
