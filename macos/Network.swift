// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import Foundation
import CryptoKit

private final class NoRedirect: NSObject, URLSessionTaskDelegate {
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }
}

enum PSN {
    enum Failure: Error { case signIn, network, invalid, changed }
    static let date: DateFormatter = {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.dateFormat = "yyyy-MM-dd HH:mm:ss z"
        return f
    }()
    static func fingerprint(_ uid: Data, _ mac: Data) -> Data {
        Data(SHA256.hash(data: Data((uid.hex + ":" + mac.hex).utf8)))
    }
    static func login(state: String) -> URL? {
        let device = APRemote.deviceCode()
        guard !device.isEmpty else { return nil }
        return URL(string: PSNClient.LOGIN_URL.replacingOccurrences(of:"%1",with:PSNClient.CLIENT_ID)
                   + "duid="+device+"&state="+state)
    }
    static func callback(_ link: String, state: String) -> String? {
        guard !state.isEmpty, link.hasPrefix(PSNClient.REDIRECT_PAGE+"?"), link.utf8.count < 16384,
              let parts = URLComponents(string:link), parts.fragment == nil, let query = parts.queryItems,
              !query.contains(where: { $0.name == "error" }) else { return nil }
        let codes = query.filter { $0.name == "code" }
        let states = query.filter { $0.name == "state" }
        guard states.count == 1, states[0].value == state, codes.count == 1,
              let code = codes[0].value, !code.isEmpty else { return nil }
        return code
    }
    static func request(_ url: URL, body: String? = nil) async throws -> Row {
        let config = URLSessionConfiguration.ephemeral
        config.urlCache = nil
        config.httpCookieStorage = nil
        config.urlCredentialStorage = nil
        config.timeoutIntervalForResource = 25
        let session = URLSession(configuration: config,delegate: NoRedirect(),delegateQueue:nil)
        defer { session.invalidateAndCancel() }
        var req = URLRequest(url:url)
        let basic = Data((PSNClient.CLIENT_ID+":"+PSNClient.CLIENT_SECRET).utf8).base64EncodedString()
        req.setValue("Basic "+basic,forHTTPHeaderField:"Authorization")
        if let body {
            req.httpMethod = "POST"
            req.httpBody = Data(body.utf8)
            req.setValue("application/x-www-form-urlencoded",forHTTPHeaderField:"Content-Type")
        }
        let (data,response) = try await session.data(for:req)
        guard let http = response as? HTTPURLResponse else { throw Failure.network }
        if [400,401,403].contains(http.statusCode) { throw Failure.signIn }
        guard http.statusCode == 200, let object = try JSONSerialization.jsonObject(with:data) as? Row else { throw Failure.network }
        return object
    }
    static func valid(_ s: String) -> Bool { !s.isEmpty && s != "." && s != ".." && s.utf8.allSatisfy { (33...126).contains($0) } }
    static func match(_ decimal: String, previous: String) throws -> String {
        guard decimal.utf8.allSatisfy({(48...57).contains($0)}), var id = UInt64(decimal)?.littleEndian, id > 0 else { throw Failure.invalid }
        let account = withUnsafeBytes(of:&id) { Data($0).base64EncodedString() }
        guard previous.isEmpty || previous == account else { throw Failure.changed }
        return account
    }
    @MainActor static func exchange(_ profile: Profile, code: String? = nil) async throws {
        let saved = profile.values
        let refresh = saved.text("settings.psn_refresh_token")
        let account = saved.text("settings.psn_account_id")
        guard code != nil || valid(refresh) else { throw Failure.signIn }
        let grant = code == nil ? "grant_type=refresh_token&refresh_token=" : "grant_type=authorization_code&code="
        let scope = "psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update"
        func escape(_ s: String) -> String { s.addingPercentEncoding(withAllowedCharacters:.alphanumerics) ?? "" }
        let body = grant+escape(code ?? refresh)+"&scope="+escape(scope)+"&redirect_uri="+escape(PSNClient.REDIRECT_PAGE)
        let response = try await request(URL(string:PSNClient.TOKEN_URL)!,body:body)
        let token = response.text("access_token"), next = response.text("refresh_token"), ttl = response.int("expires_in")
        guard valid(token),valid(next),ttl > 0,ttl < 315360000 else { throw Failure.invalid }
        var changes: Row = ["settings.psn_auth_token":token,"settings.psn_refresh_token":next,
            "settings.psn_auth_token_expiry":date.string(from:Date().addingTimeInterval(Double(ttl)))]
        if code != nil {
            let user = try await request(URL(string:PSNClient.TOKEN_URL+"/"+escape(token))!)
            changes["settings.psn_account_id"] = try match(user.text("user_id"),previous:account)
        }
        try Task.checkCancellation()
        let current = profile.values
        guard current.text("settings.psn_refresh_token") == refresh, current.text("settings.psn_account_id") == account,
              profile.save(changes) else { throw Failure.changed }
    }
    @MainActor static func list(_ profile: Profile) async throws -> Row {
        var renewed = false
        while true {
            try Task.checkCancellation()
            let v = profile.values
            let access = v.text("settings.psn_auth_token")
            guard Data(base64Encoded:v.text("settings.psn_account_id"))?.count == 8 else { throw Failure.signIn }
            if !renewed && (!valid(access) || (date.date(from:v.text("settings.psn_auth_token_expiry"))?.timeIntervalSinceNow ?? 0) <= 60) {
                try await exchange(profile)
                renewed = true
                continue
            }
            let row: Row = await withCheckedContinuation { cont in APRemote.list(access) { cont.resume(returning:$0) } }
            try Task.checkCancellation()
            guard profile.values.text("settings.psn_auth_token") == access else { throw Failure.changed }
            if row.flag("unauthorized") {
                if renewed { throw Failure.signIn }
                try await exchange(profile)
                renewed = true
            } else {
                if row.flag("failed") { throw Failure.network }
                return row
            }
        }
    }
}
