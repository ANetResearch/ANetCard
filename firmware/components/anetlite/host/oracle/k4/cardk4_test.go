// Oracle for anetlite (firmware 0.6.2): how ANetCore's Open
// treats inner key 14 (the grant) and inner keys of 64 and above, whose values
// it keeps as received (CORE-K4). It is an internal test of package seal: copy
// it into seal/ of an export of ANetCore (wp/v4-core, commit 3deafe4) and run
//
//	CARDK4_OUT=/path/to/k4-1.json go test ./seal -run TestCardK4 -count=1
//
// (host/oracle/k4/gen.sh does this). It seals each value of a corpus (curated
// spellings and a deterministic random set) under key 14 and under key 64 of
// an otherwise valid inner message, signs the preimage when ANetCore can build
// one, opens the envelope with Open and records the outcome. A few envelopes
// are kept whole, with their signature, so the card can check the preimage
// too.
package seal

import (
	"bytes"
	"crypto/ecdh"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"math/rand"
	"os"
	"sort"
	"strings"
	"testing"

	"crypto/hpke"
)

const k4From = "bafyreihnnooeomsi5widaw5oc2xiisivmuipzalyxxb7mybqwu4uj7ipay"
const k4To = "bafyreicg3paeuo2nt4n575adgnovtr2y7aizti7643fxhk6zbmiaaa7q7y"
const k4TS = uint64(1767225600000)

func k4Seed(role string) []byte {
	d := sha256.Sum256([]byte("anetlite/v062/K4-1/" + role))
	return d[:]
}

type k4Keys struct {
	sender    ed25519.PrivateKey
	recipient *KeyPair
}

func newK4Keys(t *testing.T) *k4Keys {
	sk, err := ecdh.X25519().NewPrivateKey(k4Seed("recipient"))
	if err != nil {
		t.Fatal(err)
	}
	pub := NewEncKey(SuiteX25519, sk.PublicKey().Bytes(), k4TS-86400000, k4TS+30*86400000)
	return &k4Keys{sender: ed25519.NewKeyFromSeed(k4Seed("sender")), recipient: &KeyPair{Public: pub, Private: sk.Bytes()}}
}

// rawFieldMap encodes m with its keys ascending and its values as given: the
// encoding Open's decodeFields compares with, for values a Go map cannot
// re-encode.
func rawFieldMap(m fieldMap) []byte {
	keys := make([]uint64, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Slice(keys, func(i, j int) bool { return keys[i] < keys[j] })
	out := cborHead(majorMap, uint64(len(keys)))
	for _, k := range keys {
		out = append(out, cborHead(majorUint, k)...)
		out = append(out, m[k]...)
	}
	return out
}

func cborHead(major byte, v uint64) []byte {
	switch {
	case v < 24:
		return []byte{major<<5 | byte(v)}
	case v <= 0xff:
		return []byte{major<<5 | 24, byte(v)}
	case v <= 0xffff:
		return []byte{major<<5 | 25, byte(v >> 8), byte(v)}
	case v <= 0xffffffff:
		return []byte{major<<5 | 26, byte(v >> 24), byte(v >> 16), byte(v >> 8), byte(v)}
	}
	b := []byte{major<<5 | 27}
	for i := 7; i >= 0; i-- {
		b = append(b, byte(v>>(8*i)))
	}
	return b
}

// sealRaw seals a valid one-layer message whose inner field key carries the
// value raw as received. It returns the envelope and whether the signature is
// real (false when ANetCore builds no preimage for the fields).
func (k *k4Keys) sealRaw(t *testing.T, key uint64, raw []byte) ([]byte, bool) {
	in := &SealedInner{From: k4From, KeyStateSeq: 0, To: k4To, Type: TypeMessage, IX: "", MID: bytes.Repeat([]byte{7}, 16),
		TS: k4TS, Exp: k4TS + 86400000, Body: []byte("k4 body")}
	fields, err := in.fieldMap()
	if err != nil {
		t.Fatal(err)
	}
	fields[key] = append([]byte(nil), raw...)
	rec := &k.recipient.Public
	p := params(rec.Suite)
	pk, err := p.kem.NewPublicKey(rec.Pub)
	if err != nil {
		t.Fatal(err)
	}
	info, err := HPKEInfo(k4To, rec.Suite, rec.KID)
	if err != nil {
		t.Fatal(err)
	}
	enc, sender, err := hpke.NewSender(pk, p.kdf, p.aead, info)
	if err != nil {
		t.Fatal(err)
	}
	sig, signed := make([]byte, SigLen), false
	if pre, err := sigPreimage(fields, enc, rec.KID, rec.Suite, nil, nil); err == nil {
		sig, signed = ed25519.Sign(k.sender, pre), true
	}
	fields[keySig] = enc4(t, sig)
	pt := wrapOf(t, rawFieldMap(fields))
	ct, err := sender.Seal(nil, pt)
	if err != nil {
		t.Fatal(err)
	}
	env := SealedEnvelope{V: EnvelopeVersion, To: k4To, Suite: rec.Suite, KID: rec.KID, Enc: enc, CT: ct}
	b, err := env.Marshal()
	if err != nil {
		t.Fatal(err)
	}
	if b, err = SetAccess(b, &Access{Kind: 0}); err != nil {
		t.Fatal(err)
	}
	return b, signed
}

func enc4(t *testing.T, v any) []byte {
	b, err := encodeField(v)
	if err != nil {
		t.Fatal(err)
	}
	return b
}

type k4Outcome struct {
	Opened       bool   `json:"opened"`
	Reason       string `json:"reason,omitempty"`
	SigOK        bool   `json:"sig_ok"`
	GrantDecodes bool   `json:"grant_decodes"`
}

func (k *k4Keys) open(env []byte, key uint64) k4Outcome {
	op, err := Open(env, k4To, StaticKeyRing{k.recipient}, nil)
	if err != nil {
		var e *Error
		if errors.As(err, &e) {
			return k4Outcome{Reason: e.Reason}
		}
		return k4Outcome{Reason: err.Error()}
	}
	o := k4Outcome{Opened: true, SigOK: ed25519.Verify(k.sender.Public().(ed25519.PublicKey), op.Preimage, op.Inner.Sig)}
	if key == keyGrant {
		_, gerr := UnmarshalGrant(op.Inner.Grant)
		o.GrantDecodes = gerr == nil
	}
	return o
}

type k4Item struct {
	Name string
	Raw  []byte
}

func h(s string) []byte {
	b, err := hex.DecodeString(strings.ReplaceAll(s, " ", ""))
	if err != nil {
		panic(err)
	}
	return b
}

func rep(s string, n int) string {
	out := ""
	for i := 0; i < n; i++ {
		out += s
	}
	return out
}

func k4Curated(t *testing.T) []k4Item {
	items := []k4Item{
		{"canonical map", h("a201000201")},
		{"uint, head longer than needed", h("1801")},
		{"uint, nine-byte head", h("1b0000000000000001")},
		{"negative, head longer than needed", h("3800")},
		{"byte string, length head longer than needed", h("59000100")},
		{"text, length head longer than needed", h("780161")},
		{"array, count head longer than needed", h("980100")},
		{"map, count head longer than needed", h("b8010000")},
		{"map key, head longer than needed", h("a1180100")},
		{"indefinite array", h("9f0102ff")},
		{"indefinite map", h("bf0102ff")},
		{"indefinite byte string", h("5f41004101ff")},
		{"indefinite text", h("7f61616162ff")},
		{"empty indefinite byte string", h("5fff")},
		{"indefinite byte string with a text chunk", h("5f6161ff")},
		{"indefinite byte string with an indefinite chunk", h("5f5fffff")},
		{"indefinite map with a key and no value", h("bf01ff")},
		{"indefinite array, no break", h("9f01")},
		{"keys in descending order", h("a2020001 00")},
		{"repeated key", h("a2010001 00")},
		{"repeated key, second with a longer head", h("a201001801 00")},
		{"text key", h("a1616100")},
		{"repeated text key, second indefinite", h("a2616100 7f6161ff00")},
		{"byte string key", h("a1410000")},
		{"repeated byte string key", h("a241000041 0000")},
		{"text and byte string keys alike", h("a2616100416100")},
		{"negative key", h("a12000")},
		{"array key", h("a1810000")},
		{"map key", h("a1a000")},
		{"empty array key", h("a18000")},
		{"float key", h("a1f93c0000")},
		{"float keys 1.0 as half and single", h("a2f93c0000fa3f80000000")},
		{"float keys +0 and -0", h("a2f9000000f9800000")},
		{"float keys NaN twice", h("a2f97e0000f97e0000")},
		{"uint key 1 and float key 1.0", h("a20100f93c0000")},
		{"false key", h("a1f400")},
		{"false key twice", h("a2f400f400")},
		{"null and undefined keys", h("a2f600f700")},
		{"simple 0 key twice", h("a2e000e000")},
		{"half float", h("f93c00")},
		{"single float", h("fa3f800000")},
		{"double float", h("fb3ff0000000000000")},
		{"NaN", h("f97e00")},
		{"infinity", h("f97c00")},
		{"simple 0", h("e0")},
		{"simple 19", h("f3")},
		{"undefined", h("f7")},
		{"simple 32", h("f820")},
		{"simple 255", h("f8ff")},
		{"false in two bytes", h("f814")},
		{"simple 0 in two bytes", h("f800")},
		{"simple 31 in two bytes", h("f81f")},
		{"tag 0", h("c060")},
		{"self-describe tag", h("d9d9f7a0")},
		{"tag inside a map", h("a101c100")},
		{"invalid UTF-8", h("62fffe")},
		{"overlong UTF-8", h("62c080")},
		{"UTF-8 surrogate", h("63eda080")},
		{"UTF-8 split across chunks", h("7f61c361a9ff")},
		{"invalid UTF-8 in a map key", h("a162fffe00")},
		{"reserved additional information 28", h("1c")},
		{"break alone", h("ff")},
		{"break in a definite array", h("81ff")},
		{"negative beyond int64", h("3bffffffffffffffff")},
		{"negative beyond int64 as a key", h("a13bffffffffffffffff00")},
		{"largest uint", h("1bffffffffffffffff")},
		{"truncated", h("5820")},
		{"two items", h("0102")},
		{"non-map grant: uint", h("05")},
		{"non-map grant: text", h("6161")},
		{"non-map grant: array", h("8101")},
		{"empty map", h("a0")},
	}
	for n := 28; n <= 33; n++ {
		items = append(items, k4Item{"arrays nested " + itoa(n), h(rep("81", n) + "00")})
		items = append(items, k4Item{"indefinite arrays nested " + itoa(n), h(rep("9f", n) + "00" + rep("ff", n))})
		items = append(items, k4Item{"arrays nested " + itoa(n) + " around an indefinite string", h(rep("81", n) + "5f4100ff")})
		items = append(items, k4Item{"maps nested " + itoa(n), h(rep("a101", n) + "00")})
		items = append(items, k4Item{"arrays nested " + itoa(n) + ", the innermost empty", h(rep("81", n-1) + "80")})
		items = append(items, k4Item{"maps nested " + itoa(n) + ", the innermost empty", h(rep("a101", n-1) + "a0")})
	}
	items = append(items,
		k4Item{"map with 300 distinct keys", h("b9012c" + func() string {
			out := ""
			for i := 0; i < 300; i++ {
				out += hex.EncodeToString(cborHead(majorUint, uint64(i))) + "00"
			}
			return out
		}())},
		k4Item{"map with 300 keys, the last repeating the first", h("b9012c" + func() string {
			out := ""
			for i := 0; i < 299; i++ {
				out += hex.EncodeToString(cborHead(majorUint, uint64(i))) + "00"
			}
			return out + "0000"
		}())},
		k4Item{"map of 40 distinct keys of four kinds", h(k4Mixed(""))},
		k4Item{"map of 42 keys with 0.0 and -0.0", h(k4Mixed("f9000000f9800000"))},
		k4Item{"map of 42 keys with null and undefined", h(k4Mixed("f600f700"))},
		k4Item{"map of 42 keys with two NaN", h(k4Mixed("f97e0000f97e0000"))},
		k4Item{"map of 41 keys, text e twice", h(k4Mixed("616500"))},
		k4Item{"float keys: half subnormal and its single", h("a2f9000100fa3380000000")},
		k4Item{"float keys: single NaN and half NaN", h("a2fa7fc0000000f97e0000")},
		k4Item{"float keys: infinity as half and double", h("a2f97c0000fb7ff000000000000000")},
		k4Item{"keys: simple 32 and simple 33", h("a2f82000f82100")},
		k4Item{"keys: true and simple 21 in two bytes", h("a2f500f81500")},
		k4Item{"keys: empty text and empty byte string", h("a2600040 00")},
		k4Item{"keys: negative -1 and uint 0", h("a2200000 00")},
		k4Item{"keys: largest negative int64 twice", h("a23b7fffffffffffffff003b7fffffffffffffff00")},
		k4Item{"array count above 131072", h("9a00020001")},
		k4Item{"map count above 131072", h("ba00020001")},
		k4Item{"byte string of 4 bytes, length in nine bytes", h("5b000000000000000400000000")},
	)
	// GRANT-2's first grant, as written and with longer or indefinite heads.
	var v struct {
		Grants []struct {
			Grant string `json:"grant"`
		} `json:"grants"`
	}
	b, err := os.ReadFile("../golden/testdata/vec-grant-2.json")
	if err != nil {
		t.Fatal(err)
	}
	if err := json.Unmarshal(b, &v); err != nil {
		t.Fatal(err)
	}
	g := h(v.Grants[0].Grant)
	items = append(items, k4Item{"GRANT-2 grant", g})
	long := append([]byte{0xb8, g[0] & 31}, g[1:]...)
	items = append(items, k4Item{"GRANT-2 grant, map head longer than needed", long})
	indef := append(append([]byte{0xbf}, g[1:]...), 0xff)
	items = append(items, k4Item{"GRANT-2 grant, indefinite map", indef})
	return items
}

// k4Mixed is a map of the unsigned keys 0-9, the negative keys -1 to -10,
// the texts a-j and the byte strings a-j (values 0), then the extra entries.
func k4Mixed(extra string) string {
	keys := ""
	for i := 0; i < 10; i++ {
		keys += hex.EncodeToString([]byte{byte(i)}) + "00"
		keys += hex.EncodeToString([]byte{0x20 | byte(i)}) + "00"
		keys += hex.EncodeToString([]byte{0x61, 'a' + byte(i)}) + "00"
		keys += hex.EncodeToString([]byte{0x41, 'a' + byte(i)}) + "00"
	}
	count := 40
	switch extra {
	case "":
	case "616500":
		count = 41
	default:
		count = 42
	}
	return hex.EncodeToString(cborHead(majorMap, uint64(count))) + keys + extra
}

func itoa(n int) string {
	if n < 10 {
		return string(rune('0' + n))
	}
	return itoa(n/10) + string(rune('0'+n%10))
}

// k4Gen writes one item at most depth levels deep, sometimes with a spelling
// the core never writes or a malformation.
func k4Gen(r *rand.Rand, depth int) []byte {
	head := func(major byte, v uint64) []byte {
		if r.Intn(6) == 0 { // a longer head than needed
			w := []int{2, 3, 5, 9}[r.Intn(4)]
			if (w == 2 && v > 0xff) || (w == 3 && v > 0xffff) || (w == 5 && v > 0xffffffff) {
				w = 9
			}
			ai := map[int]byte{2: 24, 3: 25, 5: 26, 9: 27}[w]
			b := []byte{major<<5 | ai}
			for i := w - 2; i >= 0; i-- {
				b = append(b, byte(v>>(8*i)))
			}
			return b
		}
		return cborHead(major, v)
	}
	text := func() []byte {
		pool := [][]byte{[]byte("a"), []byte("b"), []byte("ab"), {0xc3, 0xa9}, {0xff}, {0xc3}, {0xed, 0xa0, 0x80}, []byte("")}
		return pool[r.Intn(len(pool))]
	}
	str := func(major byte) []byte {
		if r.Intn(5) == 0 { // indefinite
			out := []byte{major<<5 | 31}
			for i := r.Intn(3); i > 0; i-- {
				cm := major
				if r.Intn(10) == 0 {
					cm = 5 - major // the other string major
				}
				var s []byte
				if cm == majorText {
					s = text()
				} else {
					s = []byte{byte(r.Intn(256))}
				}
				out = append(append(out, head(cm, uint64(len(s)))...), s...)
			}
			return append(out, 0xff)
		}
		var s []byte
		if major == majorText {
			s = text()
		} else {
			s = bytes.Repeat([]byte{byte(r.Intn(256))}, r.Intn(3))
		}
		return append(head(major, uint64(len(s))), s...)
	}
	choice := r.Intn(100)
	if depth <= 0 && choice >= 60 {
		choice = r.Intn(60)
	}
	switch {
	case choice < 12:
		return head(majorUint, []uint64{0, 1, 23, 24, 255, 256, 65536, 1 << 32, 1<<64 - 1}[r.Intn(9)])
	case choice < 18:
		return head(1, []uint64{0, 23, 24, 1<<63 - 1, 1 << 63, 1<<64 - 1}[r.Intn(6)])
	case choice < 26:
		return str(majorBytes)
	case choice < 36:
		return str(majorText)
	case choice < 44:
		return [][]byte{{0xf4}, {0xf5}, {0xf6}, {0xf7}, {0xe0}, {0xf3}, {0xf8, 0x20}, {0xf8, 0x14}, {0xf8, 0x00}}[r.Intn(9)]
	case choice < 50:
		return [][]byte{{0xf9, 0x3c, 0x00}, {0xf9, 0x00, 0x00}, {0xf9, 0x80, 0x00}, {0xf9, 0x7e, 0x00}, {0xf9, 0x7c, 0x00},
			{0xfa, 0x3f, 0x80, 0x00, 0x00}, {0xfb, 0x3f, 0xf0, 0, 0, 0, 0, 0, 0}}[r.Intn(7)]
	case choice < 53:
		return append([]byte{0xc1}, k4Gen(r, depth-1)...) // a tag
	case choice < 55:
		return [][]byte{{0x1c}, {0xff}, {0x5c}, {0x3f}}[r.Intn(4)] // reserved or misplaced
	case choice < 78:
		n := r.Intn(4)
		indef := r.Intn(5) == 0
		out := head(majorArray, uint64(n))
		if indef {
			out = []byte{0x9f}
		}
		for i := 0; i < n; i++ {
			out = append(out, k4Gen(r, depth-1)...)
		}
		if indef {
			out = append(out, 0xff)
		}
		return out
	default:
		n := r.Intn(4)
		indef := r.Intn(5) == 0
		out := head(majorMap, uint64(n))
		if indef {
			out = []byte{0xbf}
		}
		var keys [][]byte
		for i := 0; i < n; i++ {
			var key []byte
			switch {
			case len(keys) > 0 && r.Intn(5) == 0:
				key = keys[r.Intn(len(keys))] // a repeated key
			case r.Intn(3) == 0:
				key = k4Gen(r, 0)
			default:
				key = head(majorUint, uint64(r.Intn(4)))
			}
			keys = append(keys, key)
			out = append(append(out, key...), k4Gen(r, depth-1)...)
		}
		if indef {
			out = append(out, 0xff)
		}
		return out
	}
}

type k4Envelope struct {
	Name     string    `json:"name"`
	Key      uint64    `json:"key"`
	Item     string    `json:"item"`
	Envelope string    `json:"envelope"`
	Signed   bool      `json:"signed"`
	Outcome  k4Outcome `json:"anetcore"`
}

type k4Case struct {
	Name  string `json:"name,omitempty"`
	Item  string `json:"item"`
	Grant string `json:"grant"` // "opened" or the reason
	Ext   string `json:"ext"`
}

func TestCardK4(t *testing.T) {
	out := os.Getenv("CARDK4_OUT")
	if out == "" {
		t.Skip("CARDK4_OUT not set")
	}
	k := newK4Keys(t)
	items := k4Curated(t)
	r := rand.New(rand.NewSource(20261212))
	seen := map[string]bool{}
	for _, it := range items {
		seen[string(it.Raw)] = true
	}
	for len(items) < 1500 {
		b := k4Gen(r, 3+r.Intn(3))
		if len(b) > 160 || seen[string(b)] {
			continue
		}
		seen[string(b)] = true
		items = append(items, k4Item{Raw: b})
	}
	var envs []k4Envelope
	var cases []k4Case
	opened := map[uint64]int{}
	for i, it := range items {
		c := k4Case{Name: it.Name, Item: hex.EncodeToString(it.Raw)}
		for _, key := range []uint64{keyGrant, 64} {
			env, signed := k.sealRaw(t, key, it.Raw)
			o := k.open(env, key)
			s := o.Reason
			if o.Opened {
				s = "opened"
				opened[key]++
				if signed != o.SigOK {
					t.Errorf("%s under key %d: signed %v, signature verifies %v", it.Name, key, signed, o.SigOK)
				}
			}
			if key == keyGrant {
				c.Grant = s
			} else {
				c.Ext = s
			}
			if it.Name != "" && (i%4 == 0 || it.Name[0] == 'G') {
				envs = append(envs, k4Envelope{Name: it.Name, Key: key, Item: c.Item, Envelope: hex.EncodeToString(env), Signed: signed, Outcome: o})
			}
		}
		cases = append(cases, c)
	}
	// One case or envelope per line.
	var w bytes.Buffer
	line := func(v any) []byte {
		b, err := json.Marshal(v)
		if err != nil {
			t.Fatal(err)
		}
		return b
	}
	w.WriteString("{\n")
	for _, kv := range [][2]any{
		{"about", "anetlite/v062 K4-1: ANetCore (wp/v4-core 3deafe4) Open on values under inner key 14 and key 64 (CORE-K4); " +
			"written by host/oracle/k4/cardk4_test.go"},
		{"to", k4To},
		{"recipient_sk", hex.EncodeToString(k.recipient.Private)},
		{"recipient_kid", hex.EncodeToString(k.recipient.Public.KID)},
		{"sender_pub", hex.EncodeToString(k.sender.Public().(ed25519.PublicKey))},
	} {
		w.Write(line(kv[0]))
		w.WriteString(": ")
		w.Write(line(kv[1]))
		w.WriteString(",\n")
	}
	w.WriteString("\"envelopes\": [\n")
	for i, e := range envs {
		w.Write(line(e))
		if i+1 < len(envs) {
			w.WriteString(",")
		}
		w.WriteString("\n")
	}
	w.WriteString("],\n\"cases\": [\n")
	for i, c := range cases {
		w.Write(line(c))
		if i+1 < len(cases) {
			w.WriteString(",")
		}
		w.WriteString("\n")
	}
	w.WriteString("]\n}\n")
	if !json.Valid(w.Bytes()) {
		t.Fatal("output is not JSON")
	}
	if err := os.WriteFile(out, w.Bytes(), 0o644); err != nil {
		t.Fatal(err)
	}
	t.Logf("%d items, opened under key 14: %d, under key 64: %d; %d whole envelopes", len(items), opened[keyGrant], opened[64], len(envs))
}
