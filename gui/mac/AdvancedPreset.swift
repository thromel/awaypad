// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
import SwiftUI
import UniformTypeIdentifiers

// Portable settings only. Never serialize the profile or any string value,
// including the selected mic, speaker, controller or console name.
struct AdvancedPreset: FileDocument {
    static var readableContentTypes: [UTType] { [.json] }
    let data: Data

    enum Failure: Error { case invalid }

    private static func portable(_ option: AdvancedOption) -> Bool {
        option.value is NSNumber && option.group != "Privacy"
    }

    init(options: [AdvancedOption]) {
        var values: [String: Any] = [:]
        for option in options where Self.portable(option) { values[option.id] = option.value }
        data = (try? JSONSerialization.data(withJSONObject: ["awayPadPreset": 1, "values": values],
                                            options: [.sortedKeys, .prettyPrinted])) ?? Data()
    }

    init(configuration: ReadConfiguration) throws {
        guard let bytes = configuration.file.regularFileContents, bytes.count <= 65536 else { throw Failure.invalid }
        data = bytes
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        guard !data.isEmpty else { throw Failure.invalid }
        return FileWrapper(regularFileWithContents: data)
    }

    static func changes(_ data: Data, options: [AdvancedOption]) throws -> [String: Any] {
        guard data.count <= 65536,
              let root = try JSONSerialization.jsonObject(with: data) as? [String: Any],
              root["awayPadPreset"] as? Int == 1, let values = root["values"] as? [String: NSNumber],
              !values.isEmpty else { throw Failure.invalid }
        var changes: [String: Any] = [:]
        for (key, value) in values {
            guard let option = options.first(where: { $0.id == key }), portable(option),
                  let old = option.value as? NSNumber, value.doubleValue.isFinite,
                  (CFGetTypeID(old) == CFBooleanGetTypeID()) == (CFGetTypeID(value) == CFBooleanGetTypeID())
            else { throw Failure.invalid }
            #if AWAYPAD_STANDALONE
            guard let native = Profile.options.first(where: { $0.id == key }), native.valid(value) else {
                throw Failure.invalid
            }
            #else
            if let choices = option.data["values"] as? [NSNumber], !choices.contains(value) { throw Failure.invalid }
            if let min = option.data["min"] as? Double, let max = option.data["max"] as? Double,
               !(min...max).contains(value.doubleValue) { throw Failure.invalid }
            #endif
            if !option.matches(value) { changes[key] = value }
        }
        return changes
    }
}
