import CryptoKit
import Foundation

/// An ANet Inbox pairing text (contract 1.0):
/// `anet-inbox:1;aid=<Inbox AID>;code=<code>;name=<name>;exp=<Unix seconds>`.
public struct InboxPairText {
    public let aid: String
    public let code: String
    public let name: String
    public let expires: TimeInterval

    public init?(_ text: String) {
        let s = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard s.hasPrefix("anet-inbox:1;") else { return nil }
        var fields: [String: String] = [:]
        for field in s.dropFirst("anet-inbox:1;".count).split(separator: ";") {
            let kv = field.split(separator: "=", maxSplits: 1).map(String.init)
            if kv.count == 2 { fields[kv[0]] = kv[1] }
        }
        guard let aid = fields["aid"], isAID(aid), let code = fields["code"], !code.isEmpty,
              let exp = fields["exp"].flatMap(TimeInterval.init) else { return nil }
        self.aid = aid
        self.code = InboxPairText.normalize(code)
        self.name = String((fields["name"] ?? "").prefix(32))
        self.expires = exp
    }

    /// Spaces and dashes removed, upper case: a code may be typed in groups.
    static func normalize(_ code: String) -> String {
        code.uppercased().filter { $0 != " " && $0 != "-" }
    }

    /// HMAC-SHA256 keyed with the code over "anet-inbox-pair/1" 0x00 device
    /// AID 0x00 Inbox AID, base64url without padding. The code never travels.
    public func proof(device: String) -> String {
        var message = Data("anet-inbox-pair/1".utf8)
        message.append(0)
        message.append(Data(device.utf8))
        message.append(0)
        message.append(Data(aid.utf8))
        let mac = HMAC<SHA256>.authenticationCode(for: message, using: SymmetricKey(data: Data(code.utf8)))
        return Data(mac).base64EncodedString()
            .replacingOccurrences(of: "+", with: "-").replacingOccurrences(of: "/", with: "_")
            .replacingOccurrences(of: "=", with: "")
    }
}

/// Joins an ANet Inbox (an agent's node) on behalf of this Mac's cards: the
/// Mac registers itself (kind "registrar": it receives nothing) and every
/// paired card that has an identity, and each card gets the Inbox as a
/// contact marked "agent", through its state document.
public final class InboxLink {
    let node: Node
    let gateway: Gateway

    public init(node: Node, gateway: Gateway) {
        self.node = node
        self.gateway = gateway
    }

    /// Pairs with the Inbox of `text`; `cards` limits the cards (ids), all when nil.
    public func pair(_ text: String, cards: [String]? = nil) throws -> JSONObject {
        guard let pt = InboxPairText(text) else { throw ServiceError(400, "bad_pair_text") }
        guard pt.expires > Date().timeIntervalSince1970 else { throw ServiceError(410, "pair_text_expired") }
        let own = node.status().aid
        guard isAID(own) else { throw ServiceError(503, "node_not_running") }
        let rows = (try? gateway.store.query("SELECT id, name, aid FROM cards WHERE aid != '' AND kind = 'card' ORDER BY id")) ?? []
        let wanted = cards.map { Set($0.map { $0.uppercased() }) }
        var members: [(id: String, name: String, aid: String)] = []
        for r in rows {
            guard let id = r["id"] as? String, let aid = r["aid"] as? String, isAID(aid) else { continue }
            if let wanted, !wanted.contains(id) { continue }
            let name = (r["name"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? "ANet Card \(id)"
            members.append((id, String(name.prefix(32)), aid))
        }
        guard !members.isEmpty else { throw ServiceError(409, "no_card_with_identity") }
        guard members.count <= 7 else { throw ServiceError(400, "too_many_cards", "at most 7 at once") }
        // With an Inbox of its own running, the Mac joins as a desktop: the
        // requests come to its menu bar too, and it wakes the cards on the
        // local network. Without one it only registers the cards.
        let member = MacInbox.running
        let macName = String(Host.current().localizedName?.prefix(32) ?? "Mac")
        var devices: [JSONObject] = [member
            ? ["aid": own, "kind": "desktop", "name": macName, "features": ["ask", "result", "status"]]
            : ["aid": own, "kind": "registrar", "name": macName]]
        for m in members {
            devices.append(["aid": m.aid, "kind": "card", "name": m.name, "features": ["ask"]])
        }
        let reply = try call(pt.aid, capability: "inbox.pair/1", args: ["proof": pt.proof(device: own), "devices": devices])
        guard reply["ok"] as? Bool == true else {
            throw ServiceError(502, "pair_refused", reply.str("error") ?? "")
        }
        let inboxName = reply.obj("inbox")?.str("name") ?? (pt.name.isEmpty ? "Agent" : pt.name)
        for m in members {
            try gateway.states.addContact(m.id, ["aid": pt.aid, "name": inboxName, "card": "AGENT",
                                                 "added": Int(Date().timeIntervalSince1970), "role": "agent"])
        }
        if member {
            try MacInbox.call("POST", "/v1/upstreams", ["aid": pt.aid, "name": inboxName])
            var ups = Set((gateway.store.setting("inbox.upstreams") as? [String]) ?? [])
            ups.insert(pt.aid)
            gateway.store.setSetting("inbox.upstreams", Array(ups).sorted())
            if node.controlReachable() { try? node.allowPeer(pt.aid) }
        }
        Log.info("paired with inbox …\(pt.aid.suffix(8)) for \(members.map(\.id).joined(separator: ", "))\(member ? " and this Mac" : "")")
        return ["inbox": ["aid": pt.aid, "name": inboxName], "cards": members.map(\.id), "mac": member ? "desktop" : "registrar"]
    }

    /// One capability call through the node's A2A interface; returns the
    /// provider's JSON answer.
    func call(_ aid: String, capability: String, args: JSONObject) throws -> JSONObject {
        guard let (port, token) = node.a2aEndpoint() else { throw ServiceError(503, "node_not_running") }
        let auth = ["Authorization": "Bearer \(token)", "A2A-Version": "1.0", "Content-Type": "application/json"]
        let body: JSONObject = ["jsonrpc": "2.0", "id": 1, "method": "SendMessage", "params": [
            "message": ["role": "ROLE_USER", "messageId": "anetlocal-\(randomHex(8))",
                        "parts": [["data": ["skill": capability, "args": args]]]],
            "configuration": ["historyLength": 0]]]
        let (status, data) = try LoopbackHTTP.fetch(port: port, method: "POST", target: "/a2a/v1/agents/\(aid)/jsonrpc",
                                                    headers: auth, body: JSON.data(body), timeout: 90)
        let result = JSON.object(data)?.obj("result") ?? [:]
        let task = result.obj("task") ?? result
        guard status == 200, task.obj("status")?.str("state") == "TASK_STATE_COMPLETED" else {
            let reason = (task.obj("metadata")?.str("anet.reason")) ?? JSON.object(data)?.obj("error")?.str("message") ?? "no_answer"
            throw ServiceError(502, "inbox_unreachable", reason)
        }
        for artifact in task["artifacts"] as? [JSONObject] ?? [] {
            for part in artifact["parts"] as? [JSONObject] ?? [] {
                guard let d = part.obj("data") else { continue }
                // The requester sees the provider's answer as the data part;
                // evidence.observed_state carries it as text elsewhere.
                if let observed = d.obj("evidence")?.str("observed_state"), let obj = JSON.object(Data(observed.utf8)) {
                    return obj
                }
                return d
            }
        }
        throw ServiceError(502, "inbox_no_answer")
    }
}
