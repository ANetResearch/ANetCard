// Command oracle writes tests/testdata/grant-v2-1.json: grant-only messages
// (anet.peercred/1, empty body) whose grants carry Grant keys 7 and 8 of ANet
// connectivity v2, sealed and opened by ANetCore. The host tests open the
// envelopes with anetlite and check the signature preimage, the ack key and
// the grant (tests/test_access.cc).
//
// ANetCore v0.16.2 (the export in build/anetcore that make test creates)
// seals and opens these envelopes unchanged: the inner grant travels as raw
// CBOR. Its grant decoder refuses key 7 and key 8, which is what a card
// before firmware 0.6.2 does; the file records that refusal.
//
// Seal draws its ephemeral key at random, so a new run gives new envelope
// bytes; every other value is fixed. Run from the host directory:
//
//	make build/anetcore/.done && (cd oracle && go run . > ../tests/testdata/grant-v2-1.json)
package main

import (
	"bytes"
	"crypto/ecdh"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"

	"github.com/ANetResearch/ANetCore/coredet"
	"github.com/ANetResearch/ANetCore/seal"
	"github.com/fxamacker/cbor/v2"
)

const (
	ts       = uint64(1767225600000) // Appendix A ts
	dayMS    = uint64(86400000)
	agentAID = "bafyreihnnooeomsi5widaw5oc2xiisivmuipzalyxxb7mybqwu4uj7ipay" // Appendix A agent AID
	hubAID   = "bafyreicg3paeuo2nt4n575adgnovtr2y7aizti7643fxhk6zbmiaaa7q7y" // Appendix A hub AID
	cardAID  = "bafyreifhmgdofcos57yx2v5lzwljsqfc4mlrn2gykylcewpskc2f5blb7e" // the recipient (an AID of GRANT-1)

	// Appendix A vectors.
	peercred1 = "a5010102582044dd4ea0fe88f707122d8cd57eb8e9b4a349c08b15af42b7a1334e502efad50403782568747470733a2f2f" +
		"6875622e6167656e746e6574776f726b2e6f72672e636e3a383434332f04825220010db8000000000000000000000007a2a9" +
		"46cb007107a2a9051b0000019b9ae72c00"
	peercred2 = "a4010102582044dd4ea0fe88f707122d8cd57eb8e9b4a349c08b15af42b7a1334e502efad50403782668747470733a2f2f" +
		"687562322e6167656e746e6574776f726b2e6f72672e636e3a383434332f051b0000019b9ae72c00"
	grantKey8One   = "81783b6261667972656964326a7262357564647a70336b6e34647267337868746871726675793377697262766a6c686e70646a357271346a7a6d34783779"
	grantKey8Empty = "80"
)

func seed(role string) []byte {
	d := sha256.Sum256([]byte("anetlite/v062/GRANTV2-1/" + role))
	return d[:]
}

func must[T any](v T, err error) T {
	if err != nil {
		fmt.Fprintln(os.Stderr, "oracle:", err)
		os.Exit(1)
	}
	return v
}

func unhex(s string) []byte { return must(hex.DecodeString(s)) }

func raw(v any) cbor.RawMessage { return must(coredet.Marshal(v)) }

type caseOut struct {
	Name        string `json:"name"`
	Grant       string `json:"grant"`
	Envelope    string `json:"envelope"`
	AckKey      string `json:"ack_key"`
	SigPreimage string `json:"sig_preimage"`
	V016Grant   string `json:"v016_grant"`
}

func main() {
	sender := ed25519.NewKeyFromSeed(seed("sender"))
	mbox := ed25519.NewKeyFromSeed(seed("mbox"))
	holder := ed25519.NewKeyFromSeed(seed("holder"))
	rsk := must(ecdh.X25519().NewPrivateKey(seed("recipient")))
	rpub := rsk.PublicKey().Bytes()
	enc := seal.NewEncKey(seal.SuiteX25519, rpub, ts-dayMS, ts+dayMS)
	ring := seal.StaticKeyRing{&seal.KeyPair{Public: enc, Private: rsk.Bytes()}}

	body := seal.CapBody{Type: seal.CapType, Owner: agentAID, Epoch: 1, CapID: bytes.Repeat([]byte{0x11}, 16),
		Class: seal.CapClassContact, CapExp: ts + 7*dayMS, Holder: holder.Public().(ed25519.PublicKey)}
	bodyRaw := must(body.Marshal())
	capRaw := raw(seal.Cap{Body: bodyRaw, Sig: ed25519.Sign(mbox, bodyRaw)})

	cases := []struct{ name, peer, mbox string }{
		{"PEERCRED-1 and GRANT-KEY8-1", peercred1, grantKey8One},
		{"PEERCRED-2 and GRANT-KEY8-2", peercred2, grantKey8Empty},
	}
	var out []caseOut
	for i, c := range cases {
		grant := raw(map[uint64]cbor.RawMessage{
			1: capRaw, 2: raw(holder.Seed()), 3: raw(hubAID),
			7: unhex(c.peer), 8: unhex(c.mbox),
		})
		mid := make([]byte, 16)
		for k := range mid {
			mid[k] = byte(0x20 + 16*i + k)
		}
		inner := &seal.SealedInner{From: agentAID, To: cardAID, Type: "anet.peercred/1", IX: "", MID: mid,
			TS: ts, Exp: ts + 14*dayMS, Grant: grant}
		sign := func(pre []byte) ([]byte, uint64) { return ed25519.Sign(sender, pre), 0 }
		env, ack := must2(seal.Seal(inner, &enc, sign, seal.SealOpts{}))
		env = must(seal.SetAccess(env, &seal.Access{Kind: seal.AccessKindSession}))
		op := must(seal.Open(env, cardAID, ring, nil))
		if len(op.Inner.Body) != 0 || !bytes.Equal(op.Grant, grant) || op.AckKey != ack ||
			!ed25519.Verify(sender.Public().(ed25519.PublicKey), op.Preimage, op.Inner.Sig) {
			fmt.Fprintln(os.Stderr, "oracle: the opened envelope differs from the sealed one")
			os.Exit(1)
		}
		v016 := "kept"
		if _, err := seal.UnmarshalGrant(grant); err != nil {
			v016 = err.Error()
		}
		out = append(out, caseOut{c.name, hex.EncodeToString(grant), hex.EncodeToString(env),
			hex.EncodeToString(ack[:]), hex.EncodeToString(op.Preimage), v016})
	}
	doc := map[string]any{
		"id": "GRANTV2-1",
		"about": "Grant-only messages (anet.peercred/1, empty body) with Grant keys 7 and 8, sealed and opened by " +
			"ANetCore v0.16.2 (host/oracle). Keys: Ed25519 and X25519 seeds SHA-256(\"anetlite/v062/GRANTV2-1/\" + role).",
		"ts":        ts,
		"sender":    map[string]string{"aid": agentAID, "pub": hex.EncodeToString(sender.Public().(ed25519.PublicKey))},
		"mbox":      map[string]any{"epoch": 1, "pub": hex.EncodeToString(mbox.Public().(ed25519.PublicKey))},
		"recipient": map[string]string{"aid": cardAID, "sk": hex.EncodeToString(rsk.Bytes()), "pub": hex.EncodeToString(rpub), "kid": hex.EncodeToString(enc.KID)},
		"home":      hubAID,
		"cap_exp":   body.CapExp,
		"cases":     out,
	}
	b := must(json.MarshalIndent(doc, "", "  "))
	os.Stdout.Write(append(b, '\n'))
}

func must2[A, B any](a A, b B, err error) (A, B) {
	if err != nil {
		fmt.Fprintln(os.Stderr, "oracle:", err)
		os.Exit(1)
	}
	return a, b
}
