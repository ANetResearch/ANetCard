import XCTest
@testable import ANetLocalCore

final class VoiceTests: XCTestCase {
    let beijing = TimeZone(secondsFromGMT: 8 * 3600)!

    /// The decision word as sscanf("%15s") and tolower read it.
    func testDecisionWord() {
        XCTAssertNil(VoiceRouter.decision("conver", final: false))
        XCTAssertEqual(VoiceRouter.decision("conversation\n你好", final: false)?.word, "conversation")
        XCTAssertEqual(VoiceRouter.decision("  TODO\nTITLE: x", final: false)?.word, "todo")
        XCTAssertEqual(VoiceRouter.decision("ignore", final: true)?.word, "ignore")
        // Fifteen bytes at most: an answer without a decision line.
        XCTAssertEqual(VoiceRouter.decision("今天天气很好，适合出门。", final: false)?.word.utf8.count, 15)
    }

    func testFieldsAndDue() {
        let body = "TITLE: 给王经理打电话\nDETAIL：确认合同细节\nDUE: 2026-12-07 09:00\nSAY: 好的，明天上午九点提醒你。"
        XCTAssertEqual(VoiceRouter.field(body, "TITLE", size: 72), "给王经理打电话")
        XCTAssertEqual(VoiceRouter.field(body, "detail", size: 160), "确认合同细节")
        XCTAssertEqual(VoiceRouter.field(body, "SAY", size: 200), "好的，明天上午九点提醒你。")
        XCTAssertNil(VoiceRouter.field(body, "NOPE", size: 10))
        // Byte limits cut on a character boundary.
        XCTAssertEqual(VoiceRouter.field("TITLE: 一二三四五", "TITLE", size: 8), "一二")
        let due = VoiceRouter.parseDue(VoiceRouter.field(body, "DUE", size: 40)!, tz: beijing)
        XCTAssertEqual(due, 1_796_605_200)   // 2026-12-07 01:00 UTC
        XCTAssertEqual(VoiceRouter.parseDue("-", tz: beijing), 0)
        XCTAssertEqual(VoiceRouter.parseDue("明天", tz: beijing), 0)
    }

    func testFormatNowAndPrompt() {
        let d = Date(timeIntervalSince1970: 1_796_537_100)   // 2026-12-06 06:05 UTC, a Sunday
        XCTAssertEqual(VoiceRouter.formatNow(d, tz: beijing), "2026-12-06 周日 14:05")
        let p = VoiceRouter.prompt(now: "X", listen: false, modeText: VoiceRouter.modeText("talk"))
        XCTAssertTrue(p.contains("现在是 X。\n"))
        XCTAssertTrue(p.contains("应当安静记录。当前模式下不要输出 capture。\n"))
        XCTAssertTrue(p.hasSuffix("当前模式：talk（用户按住按键对你说话）。"))
        XCTAssertTrue(VoiceRouter.prompt(now: "X", listen: true, modeText: "m").contains("应当安静记录。\nignore"))
    }

    /// A conversation streams its body; the decision line is not part of it.
    func testRouteStreamConversation() {
        var r = RouteStream(listen: false)
        var out = ""
        for piece in ["conv", "ersation", "\n", "明天", "北京晴。", "最高五度。"] { out += r.push(piece) }
        out += r.finish()
        XCTAssertEqual(r.decision, .conversation)
        XCTAssertEqual(out, "明天北京晴。最高五度。")
        XCTAssertEqual(r.reply, "明天北京晴。最高五度。")
    }

    /// Without a decision line the whole answer is the reply (the card's fallback).
    func testRouteStreamFallbackAndOthers() {
        var r = RouteStream(listen: false)
        var out = r.push("你好，我是 ANet Card 的助手。")
        out += r.finish()
        XCTAssertEqual(r.decision, .conversation)
        XCTAssertEqual(out, "你好，我是 ANet Card 的助手。")

        var c = RouteStream(listen: false)
        XCTAssertEqual(c.push("capture\n"), "")
        XCTAssertEqual(c.decision, .ignore)          // capture is only for listen
        var l = RouteStream(listen: true)
        _ = l.push("capture\n")
        XCTAssertEqual(l.decision, .capture)
        var t = RouteStream(listen: false)
        XCTAssertEqual(t.push("todo\nTITLE: 开会\n"), "")
        _ = t.finish()
        XCTAssertEqual(t.decision, .todo)
        XCTAssertEqual(VoiceRouter.field(t.body, "TITLE", size: 72), "开会")
    }

    /// Characters that arrive in two pieces are passed whole.
    func testRouteStreamPieces() {
        var r = RouteStream(listen: false)
        let out = r.push("conversation\n好") + r.push("的。") + r.finish()
        XCTAssertEqual(out, "好的。")
    }

    func testSentenceSplitter() {
        var s = SentenceSplitter()
        var out: [String] = []
        for piece in ["好的。", "明天北京晴，", "最高气温五度。", "记得带伞！", "还有", "别的吗？"] { out += s.push(piece) }
        out += s.flush()
        // "好的。" is short and joins the next sentence; an end is taken once the next character arrives.
        XCTAssertEqual(out, ["好的。明天北京晴，最高气温五度。", "记得带伞！", "还有别的吗？"])

        var q = SentenceSplitter()
        XCTAssertEqual(q.push("他说：“走吧。”然后"), ["他说：“走吧。”"])
        XCTAssertEqual(q.flush(), ["然后"])

        var n = SentenceSplitter()
        XCTAssertEqual(n.push("第一行内容\n第二行"), ["第一行内容"])
        XCTAssertEqual(n.flush(), ["第二行"])

        var long = SentenceSplitter()
        let run = String(repeating: "很长的句子没有句号，", count: 7)
        XCTAssertEqual(long.push(run).first, String(repeating: "很长的句子没有句号，", count: 7))
    }

    func testParams() throws {
        let q: [String: String] = ["mode": "listen", "readout": "1", "session": "42", "tz": "+08:00", "now": "1765001100"]
        let p = try VoiceParams.parse { q[$0] }
        XCTAssertEqual(p.mode, "listen")
        XCTAssertTrue(p.readout)
        XCTAssertEqual(p.session, "42")
        XCTAssertEqual(p.tz.secondsFromGMT(), 8 * 3600)
        XCTAssertEqual(p.now.timeIntervalSince1970, 1_765_001_100)
        let j: JSONObject = ["mode": "talk", "readout": 0, "session": 7, "text": "你好"]
        let p2 = try VoiceParams.parse { j[$0] }
        XCTAssertFalse(p2.readout)
        XCTAssertEqual(p2.session, "7")
        XCTAssertEqual(p2.text, "你好")
        XCTAssertThrowsError(try VoiceParams.parse { ["mode": "shout"][$0] })
        XCTAssertThrowsError(try VoiceParams.parse { ["tz": "Asia/Shanghai"][$0] })
    }

    func testMuLawEncodeRoundTrip() {
        // Every mu-law code decodes to a sample that encodes back to the same code
        // (except negative zero, 0x7F, which is the same sample as 0xFF).
        let codes = Data((0...255).map { UInt8($0) })
        let back = Audio.muLawEncode(Audio.muLaw(codes))
        for i in 0..<256 where i != 0x7F { XCTAssertEqual(back[i], UInt8(i), "code \(i)") }
    }

    func testFrame() {
        let f = FrameSink.frame(2, Data(repeating: 7, count: 0x01_02_03))
        XCTAssertEqual(Array(f.prefix(4)), [2, 1, 2, 3])
        XCTAssertEqual(f.count, 4 + 0x01_02_03)
    }

    func testCardStateMerge() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("anetlocal-test-\(randomHex(4))")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let store = try Store(path: dir.appendingPathComponent("t.sqlite"))
        let states = CardStates(store: store)
        let a = "bafyreiamv7l6aww6oeup3i4mrtvbes5ha7xg4sr2x4gqakzqt3xkxg6g44"
        let b = "bafyreicfxsg5yv2kqhnx6zjv3a5yq4ozsm7atbbr7d6e2xyo7hxwq3pjxm"

        // A new card: defaults at rev 0; the card writes its whole state.
        XCTAssertEqual(states.fetch("C1", since: nil).int("rev"), 0)
        var d = try states.put("C1", ["rev": 0, "name": "林", "phrases": ["好的"],
                                      "contacts": [["aid": a, "name": "甲"], ["aid": b, "name": "乙"]]])
        XCTAssertEqual(d.int("rev"), 1)
        XCTAssertEqual(d["phrases"] as? [String], ["好的"])
        XCTAssertEqual(states.fetch("C1", since: 1).bool("unchanged"), true)

        // The Mac edits the phrases and deletes contact a (rev 2, 3).
        _ = try states.edit("C1", ["phrases": ["会后回你", "稍等"]])
        try states.removeContact("C1", aid: a)
        XCTAssertEqual(states.view("C1").bool("pending"), true)

        // The card, still at rev 1, changes the phrases and its name, and adds a contact.
        let c = "bafyreigx2lmzv7d5hq3cwyrk4nfbtj6aiwxo5ue3pqzlsv7mcyrhkd2f4u"
        d = try states.put("C1", ["rev": 1, "name": "林二", "phrases": ["收到"],
                                  "contacts": [["aid": a, "name": "甲"], ["aid": b, "name": "乙"], ["aid": c, "name": "丙"]]])
        XCTAssertEqual(d["phrases"] as? [String], ["会后回你", "稍等"])       // the Mac's edit wins
        XCTAssertEqual(d.str("name"), "林二")                                  // the card's own change is kept
        XCTAssertEqual((d["contacts"] as? [JSONObject])?.compactMap { $0.str("aid") }, [b, c])   // a stays deleted
        XCTAssertEqual(d.int("rev"), 4)
        XCTAssertEqual(states.view("C1").bool("pending"), false)

        // Validation.
        XCTAssertThrowsError(try states.edit("C1", ["home": ["messages", "messages", "todos", "ask"]]))
        XCTAssertThrowsError(try states.edit("C1", ["settings": ["volume": 11]]))
        XCTAssertThrowsError(try states.put("C1", ["rev": 4, "phrases": [String(repeating: "长", count: 13)]]))
        let e = try states.edit("C1", ["home": ["ask", "today", "anet", "settings"], "settings": ["readout": "always"]])
        XCTAssertEqual(e["home"] as? [String], ["ask", "today", "anet", "settings"])
        XCTAssertEqual(e.obj("settings")?.str("readout"), "always")
        XCTAssertEqual(e.obj("settings")?.int("volume"), 8)
    }

    func testCardStateScreenSettings() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("anetlocal-test-\(randomHex(4))")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let states = CardStates(store: try Store(path: dir.appendingPathComponent("t.sqlite")))

        // Defaults: 30 s on battery and on external power.
        let d = states.fetch("C2", since: nil)
        XCTAssertEqual(d.obj("settings")?.int("screen_off_s"), 30)
        XCTAssertEqual(d.obj("settings")?.int("screen_off_ac_s"), 30)

        // 0 keeps the screen on; both keys take the same values, from the Mac and from the card.
        var e = try states.edit("C2", ["settings": ["screen_off_s": 0, "screen_off_ac_s": 600]])
        XCTAssertEqual(e.obj("settings")?.int("screen_off_s"), 0)
        XCTAssertEqual(e.obj("settings")?.int("screen_off_ac_s"), 600)
        e = try states.put("C2", ["rev": e.int("rev")!, "settings": ["screen_off_ac_s": 0]])
        XCTAssertEqual(e.obj("settings")?.int("screen_off_ac_s"), 0)
        for bad: Any in [45, 1, -1, "30", true] {
            XCTAssertThrowsError(try states.edit("C2", ["settings": ["screen_off_ac_s": bad]]), "\(bad)")
            XCTAssertThrowsError(try states.put("C2", ["rev": 9, "settings": ["screen_off_s": bad]]), "\(bad)")
        }
    }

    /// Values decoded from a card's JSON body (NSNumber): 0 and 1 are numbers, true is not.
    func testCardStateJSONNumbers() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("anetlocal-test-\(randomHex(4))")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let states = CardStates(store: try Store(path: dir.appendingPathComponent("t.sqlite")))
        let body = #"{"rev":0,"settings":{"screen_off_s":0,"screen_off_ac_s":0,"auto_lock_s":0,"volume":1}}"#
        let parsed = try JSONSerialization.jsonObject(with: Data(body.utf8)) as! JSONObject
        let e = try states.put("C3", parsed)
        XCTAssertEqual(e.obj("settings")?.int("screen_off_s"), 0)
        XCTAssertEqual(e.obj("settings")?.int("auto_lock_s"), 0)
        XCTAssertEqual(e.obj("settings")?.int("volume"), 1)
        let bad = try JSONSerialization.jsonObject(with: Data(#"{"rev":9,"settings":{"volume":true}}"#.utf8)) as! JSONObject
        XCTAssertThrowsError(try states.put("C3", bad))
        // Counts of 0 and 1, and a removal that is not an AID (skipped, not refused).
        let counts = #"{"rev":0,"counts":{"contacts":1,"messages":0},"removed":["bafyreigkhuv4knq2w466"]}"#
        let c = try states.put("C3", try JSONSerialization.jsonObject(with: Data(counts.utf8)) as! JSONObject)
        XCTAssertEqual(c.obj("counts")?.int("contacts"), 1)
        let badCount = try JSONSerialization.jsonObject(with: Data(#"{"rev":0,"counts":{"contacts":true}}"#.utf8)) as! JSONObject
        XCTAssertThrowsError(try states.put("C3", badCount))
    }

    func testCardStateCardRemovesContacts() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("anetlocal-test-\(randomHex(4))")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let states = CardStates(store: try Store(path: dir.appendingPathComponent("t.sqlite")))
        let a = "bafyreiamv7l6aww6oeup3i4mrtvbes5ha7xg4sr2x4gqakzqt3xkxg6g44"
        let b = "bafyreicfxsg5yv2kqhnx6zjv3a5yq4ozsm7atbbr7d6e2xyo7hxwq3pjxm"
        let c = "bafyreigx2lmzv7d5hq3cwyrk4nfbtj6aiwxo5ue3pqzlsv7mcyrhkd2f4u"
        let aids = { (d: JSONObject) in (d["contacts"] as? [JSONObject])?.compactMap { $0.str("aid") } ?? [] }

        var d = try states.put("C3", ["rev": 0, "contacts": [["aid": a, "name": "甲"], ["aid": b, "name": "乙"], ["aid": c, "name": "丙"]]])
        XCTAssertEqual(d.int("rev"), 1)

        // The card deletes a with "removed" alone (no list): the Mac drops it and raises the rev.
        d = try states.put("C3", ["rev": 1, "removed": [a]])
        XCTAssertEqual(aids(d), [b, c])
        XCTAssertEqual(d.int("rev"), 2)
        // Sending it again changes nothing.
        d = try states.put("C3", ["rev": 2, "removed": [a]])
        XCTAssertEqual(d.int("rev"), 2)

        // A write based on rev 1 (before the deletion) cannot bring a back.
        d = try states.put("C3", ["rev": 1, "contacts": [["aid": a, "name": "甲"], ["aid": b, "name": "乙"], ["aid": c, "name": "丙"]]])
        XCTAssertEqual(aids(d), [b, c])

        // While the Mac edits the phrases (rev 3), the card, still at rev 2, deletes b and sends its list:
        // the deletion wins over the list in the same request, and the Mac's phrases are kept.
        _ = try states.edit("C3", ["phrases": ["稍等"]])
        d = try states.put("C3", ["rev": 2, "phrases": ["好的"], "contacts": [["aid": b, "name": "乙"], ["aid": c, "name": "丙"]], "removed": [b]])
        XCTAssertEqual(aids(d), [c])
        XCTAssertEqual(d["phrases"] as? [String], ["稍等"])
        let rev = d.int("rev")!
        XCTAssertEqual(rev, 4)
        d = try states.put("C3", ["rev": 3, "contacts": [["aid": b, "name": "乙"], ["aid": c, "name": "丙"]]])
        XCTAssertEqual(aids(d), [c])   // stale (rev 3 < 4): b stays deleted

        // Added again after the card received the deletion: kept.
        d = try states.put("C3", ["rev": d.int("rev")!, "contacts": [["aid": c, "name": "丙"], ["aid": b, "name": "乙二"]]])
        XCTAssertEqual(aids(d), [c, b])

        // Deleting on the Mac and on the card share one set of tombstones.
        try states.removeContact("C3", aid: c)
        d = try states.put("C3", ["rev": rev, "contacts": [["aid": c, "name": "丙"], ["aid": b, "name": "乙二"]]])
        XCTAssertEqual(aids(d), [b])

        // Validation: a list of at most 64; a bad request changes nothing.
        let before = states.view("C3")
        XCTAssertThrowsError(try states.put("C3", ["rev": 99, "name": "新", "removed": a]))
        XCTAssertThrowsError(try states.put("C3", ["rev": 99, "removed": Array(repeating: a, count: 65)]))
        XCTAssertEqual(states.view("C3").int("rev"), before.int("rev"))
        XCTAssertEqual(states.view("C3").str("name"), before.str("name"))

        // An entry that is not an AID (an incomplete one from an older card) is skipped.
        d = try states.put("C3", ["rev": states.view("C3").int("rev") ?? 0, "removed": ["not-an-aid", b]])
        XCTAssertEqual(aids(d), [])
    }
}
