import Foundation
import CryptoKit
import Security

/// Authenticates the publisher and every archive byte before any CRX is extracted.
/// The extension ID is the first 128 bits of SHA-256 of the publisher's DER SPKI key.
/// Format and algorithms: Chromium components/crx_file/crx3.proto and crx_verifier.cc.
/// RSA uses PKCS#1 v1.5, as implemented by Chromium (the proto's PSS comment is stale).
enum ChromePackage {
    enum Invalid: Error { case package }
    private static func require(_ condition: Bool) throws {
        if !condition { throw Invalid.package }
    }
    private static func u32(_ data: Data, _ offset: Int) throws -> Int {
        try require(offset >= 0 && offset <= data.count - 4)
        return Int(data.subdata(in: offset..<offset + 4).withUnsafeBytes { $0.loadUnaligned(as: UInt32.self) }.littleEndian)
    }
    static func identifier(for key: Data) -> String {
        SHA256.hash(data: key).prefix(16).map { byte in
            String(UnicodeScalar(97 + Int(byte >> 4))!) + String(UnicodeScalar(97 + Int(byte & 15))!)
        }.joined()
    }

    /// Only the small protobuf subset used by CRX3. Reject duplicate singular fields at the caller.
    private static func fields(_ data: Data) throws -> [(Int, Data)] {
        var offset = 0
        func varint() throws -> UInt64 {
            var value: UInt64 = 0
            for shift in stride(from: 0, through: 63, by: 7) {
                try require(offset < data.count)
                let byte = data[offset]; offset += 1
                try require(shift != 63 || byte <= 1)
                value |= UInt64(byte & 127) << shift
                if byte & 128 == 0 { return value }
            }
            throw Invalid.package
        }
        var result: [(Int, Data)] = []
        while offset < data.count {
            let tag = try varint()
            try require(tag >> 3 > 0 && tag >> 3 <= 536870911)
            switch tag & 7 {
            case 0: _ = try varint()
            case 1: try require(data.count - offset >= 8); offset += 8
            case 2:
                let length = try varint()
                try require(length <= UInt64(data.count - offset))
                let end = offset + Int(length)
                result.append((Int(tag >> 3), data.subdata(in: offset..<end))); offset = end
            case 5: try require(data.count - offset >= 4); offset += 4
            default: throw Invalid.package
            }
        }
        return result
    }
    private static func one(_ number: Int, in fields: [(Int, Data)]) throws -> Data {
        let values = fields.filter { $0.0 == number }
        try require(values.count == 1)
        return values[0].1
    }

    /// Security.framework imports RSA's inner PKCS#1 key, or EC's uncompressed point.
    /// Parse DER lengths strictly and require the expected SPKI algorithm identifier.
    private static func publicKey(_ spki: Data, rsa: Bool) throws -> SecKey {
        var offset = 0
        func element(_ tag: UInt8) throws -> Data {
            try require(offset + 2 <= spki.count && spki[offset] == tag); offset += 1
            var size = Int(spki[offset]); offset += 1
            if size & 128 != 0 {
                let count = size & 127
                try require(count > 0 && count <= 4 && count <= spki.count - offset && spki[offset] != 0)
                size = 0
                for _ in 0..<count { size = (size << 8) | Int(spki[offset]); offset += 1 }
                try require(size >= 128)
            }
            try require(size <= spki.count - offset)
            let value = spki.subdata(in: offset..<offset + size); offset += size
            return value
        }
        let outer = try element(0x30)
        try require(offset == spki.count)
        // Re-enter the sequence without maintaining a second DER reader.
        offset = spki.count - outer.count
        let algorithm = try element(0x30)
        let rsaOID = Data([0x06,0x09,0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x01,0x05,0x00])
        let ecOID = Data([0x06,0x07,0x2a,0x86,0x48,0xce,0x3d,0x02,0x01,0x06,0x08,0x2a,0x86,0x48,0xce,0x3d,0x03,0x01,0x07])
        try require(algorithm == (rsa ? rsaOID : ecOID))
        let bits = try element(0x03)
        try require(offset == spki.count && bits.first == 0)
        let raw = Data(bits.dropFirst())
        if !rsa { try require(raw.count == 65 && raw.first == 4) }
        let attributes: [CFString: Any] = [kSecAttrKeyType: rsa ? kSecAttrKeyTypeRSA : kSecAttrKeyTypeECSECPrimeRandom,
                                           kSecAttrKeyClass: kSecAttrKeyClassPublic]
        guard let key = SecKeyCreateWithData(raw as CFData, attributes as CFDictionary, nil) else { throw Invalid.package }
        return key
    }
    private static func verify(key: Data, signature: Data, message: Data, rsa: Bool, legacy: Bool = false) throws {
        let key = try publicKey(key, rsa: rsa)
        let algorithm: SecKeyAlgorithm = rsa ? (legacy ? .rsaSignatureMessagePKCS1v15SHA1 : .rsaSignatureMessagePKCS1v15SHA256) : .ecdsaSignatureMessageX962SHA256
        try require(SecKeyIsAlgorithmSupported(key, .verify, algorithm) &&
                    SecKeyVerifySignature(key, algorithm, message as CFData, signature as CFData, nil))
    }

    static func archive(_ data: Data, expectedID: String) throws -> Data {
        try require(expectedID.count == 32 && expectedID.allSatisfy { $0 >= "a" && $0 <= "p" })
        try require(data.count >= 12 && data.prefix(4) == Data("Cr24".utf8))
        switch try u32(data, 4) {
        case 2:
            let keySize = try u32(data, 8), signatureSize = try u32(data, 12)
            try require(keySize > 0 && keySize <= 1024 * 1024 && signatureSize > 0 && signatureSize <= 1024 * 1024)
            let end = 16 + keySize + signatureSize
            try require(end < data.count)
            let key = data.subdata(in: 16..<16 + keySize)
            try require(identifier(for: key) == expectedID)
            let zip = data.subdata(in: end..<data.count)
            try verify(key: key, signature: data.subdata(in: 16 + keySize..<end), message: zip, rsa: true, legacy: true)
            return zip
        case 3:
            let size = try u32(data, 8)
            try require(size > 0 && size <= 1024 * 1024 && size < data.count - 12)
            let header = try fields(data.subdata(in: 12..<12 + size))
            let signed = try one(10000, in: header)
            let id = try one(1, in: fields(signed))
            try require(id.count == 16)
            let encodedID = id.map { String(UnicodeScalar(97 + Int($0 >> 4))!) + String(UnicodeScalar(97 + Int($0 & 15))!) }.joined()
            try require(encodedID == expectedID)
            let zip = data.subdata(in: 12 + size..<data.count)
            var length = UInt32(signed.count).littleEndian
            var message = Data("CRX3 SignedData\0".utf8)
            withUnsafeBytes(of: &length) { message.append(contentsOf: $0) }
            message.append(signed); message.append(zip)
            var publisherVerified = false
            for (type, proof) in header where type == 2 || type == 3 {
                let parts = try fields(proof)
                let key = try one(1, in: parts), signature = try one(2, in: parts)
                // Store co-signatures do not establish the requested publisher's identity.
                try verify(key: key, signature: signature, message: message, rsa: type == 2)
                if identifier(for: key) == expectedID { publisherVerified = true }
            }
            try require(publisherVerified)
            return zip
        default: throw Invalid.package
        }
    }
}
