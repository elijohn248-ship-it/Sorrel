import CoreLocation
import Foundation
import os
import WebKit

/// Local diagnostics only (the Mac's own log, never sent anywhere): what happened to a location request, never where
/// the person is. Read with `log show --last 1h --predicate 'subsystem == "app.sorrel.browser" AND category == "location"'`.
private let locationLog = Logger(subsystem: "app.sorrel.browser", category: "location")

/// Where WebKit gets positions for websites the person allowed (`Engine.askForLocation`).
///
/// On the Mac, WebKit has no position source of its own: it builds a CoreLocation provider only on iOS, and
/// Safari supplies its own. Without one, a page that was allowed waited forever and then timed out (BUGS.md).
/// This installs a provider through WebKit's C API (`WKGeolocationManagerSetProvider`, exported, looked up at
/// run time) and feeds it from one `CLLocationManager`. WebKit calls `start` only after Birch's own question was
/// answered yes, and `stop` when no allowed page is watching any more, so CoreLocation runs only while a page
/// that the person allowed is waiting for a position.
///
/// Test runs never start CoreLocation (macOS would ask on the owner's screen): `SORREL_FAKE_LOCATION=<lat>,<lon>`
/// supplies a position, otherwise the page is told no position is available.
final class GeolocationProvider: NSObject, CLLocationManagerDelegate {
    static let shared = GeolocationProvider()

    private typealias Ref = UnsafeRawPointer
    private typealias SetProvider = @convention(c) (Ref?, UnsafeRawPointer?) -> Void
    private typealias GetManager = @convention(c) (Ref?) -> Ref?
    private typealias DidChange = @convention(c) (Ref?, Ref?) -> Void
    private typealias DidFail = @convention(c) (Ref?, Ref?) -> Void
    private typealias MakeString = @convention(c) (UnsafePointer<CChar>?) -> Ref?
    private typealias Release = @convention(c) (Ref?) -> Void
    private typealias MakePosition = @convention(c) (Double, Double, Double, Double, Bool, Double, Bool, Double,
                                                     Bool, Double, Bool, Double) -> Ref?
    private typealias Callback = @convention(c) (Ref?, UnsafeRawPointer?) -> Void
    private typealias AccuracyCallback = @convention(c) (Ref?, Bool, UnsafeRawPointer?) -> Void

    private struct API {
        let setProvider: SetProvider, getManager: GetManager, didChange: DidChange, didFail: DidFail
        let makeString: MakeString, release: Release, makePosition: MakePosition
    }

    /// WebKit's C functions, or nil if this WebKit lacks any of them (then nothing changes: pages time out).
    private let api: API? = {
        guard let h = dlopen("/System/Library/Frameworks/WebKit.framework/WebKit", RTLD_NOW) else { return nil }
        func f<T>(_ name: String, _: T.Type) -> T? { dlsym(h, name).map { unsafeBitCast($0, to: T.self) } }
        guard let a = f("WKGeolocationManagerSetProvider", SetProvider.self),
              let b = f("WKContextGetGeolocationManager", GetManager.self),
              let c = f("WKGeolocationManagerProviderDidChangePosition", DidChange.self),
              let d = f("WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage", DidFail.self),
              let e = f("WKStringCreateWithUTF8CString", MakeString.self),
              let g = f("WKRelease", Release.self),
              let p = f("WKGeolocationPositionCreate_b", MakePosition.self) else { return nil }
        return API(setProvider: a, getManager: b, didChange: c, didFail: d, makeString: e, release: g, makePosition: p)
    }()

    /// Pools already given the provider (all web views share one pool today; checked per configuration anyway).
    private var installedPools = Set<ObjectIdentifier>()
    /// WebKit's geolocation managers that asked for updates and haven't said stop.
    private var active: [Ref] = []
    private var highAccuracy = false
    private var manager: CLLocationManager?
    private var lastPosition: CLLocation?
    /// Test runs: how many times WebKit started and stopped the provider.
    private(set) var starts = 0, stops = 0

    /// WebKit's `WKGeolocationProviderV1`: { int version; const void *clientInfo; start; stop; setEnableHighAccuracy }.
    /// Written field by field into memory that lives as long as the app, so its layout is exactly C's.
    private lazy var providerStruct: UnsafeMutableRawPointer = {
        let start: Callback = { m, _ in DispatchQueue.main.async { GeolocationProvider.shared.start(m) } }
        let stop: Callback = { m, _ in DispatchQueue.main.async { GeolocationProvider.shared.stop(m) } }
        let accuracy: AccuracyCallback = { _, on, _ in DispatchQueue.main.async { GeolocationProvider.shared.setHighAccuracy(on) } }
        let p = UnsafeMutableRawPointer.allocate(byteCount: 40, alignment: 8)
        p.initializeMemory(as: UInt8.self, repeating: 0, count: 40)
        p.storeBytes(of: Int32(1), toByteOffset: 0, as: Int32.self)
        p.storeBytes(of: unsafeBitCast(start, to: UnsafeRawPointer.self), toByteOffset: 16, as: UnsafeRawPointer.self)
        p.storeBytes(of: unsafeBitCast(stop, to: UnsafeRawPointer.self), toByteOffset: 24, as: UnsafeRawPointer.self)
        p.storeBytes(of: unsafeBitCast(accuracy, to: UnsafeRawPointer.self), toByteOffset: 32, as: UnsafeRawPointer.self)
        return p
    }()

    /// Gives the configuration's process pool the provider. On the Mac the pool's Objective-C object is the C API's
    /// `WKContextRef`. Read through key-value coding: the `WKProcessPool` type itself is deprecated (one shared
    /// pool), and naming it would add a compiler warning.
    func install(for configuration: WKWebViewConfiguration) {
        guard let pool = configuration.value(forKey: "processPool") as? NSObject else { return }
        let id = ObjectIdentifier(pool)
        guard let api, !installedPools.contains(id) else { return }
        installedPools.insert(id)
        let context = UnsafeRawPointer(Unmanaged.passUnretained(pool).toOpaque())
        guard let geo = api.getManager(context) else { return }
        api.setProvider(geo, providerStruct)
    }

    var isInstalled: Bool { !installedPools.isEmpty }

    /// Called after the person chose Allow in Birch's own question, before WebKit hears it: `done(true)` once macOS
    /// lets Birch use location, `done(false)` if macOS refuses (the page is then told no, and a toast says where to
    /// change it). WebKit starts the page's own timeout the moment it hears yes, so answering while macOS's one-time
    /// "Allow Birch to use your location?" was still on screen let pages like Top Hat run out of time and report that
    /// they couldn't find you (BUGS.md, 2026-12-07). Asks macOS only if it has never been asked.
    func prepare(_ done: @escaping (Bool) -> Void) {
        let status = isQuietTest ? fakeMacStatus : locationManager().authorizationStatus
        locationLog.log("allowed by the person; macOS status \(status.rawValue, privacy: .public)")
        switch status {
        case .denied, .restricted:
            Engine.shared.warnMacLocationOff()
            done(false)
        case .notDetermined:
            waitingForMac.append(done)
            guard waitingForMac.count == 1 else { return }   // one macOS question at a time
            macAsk += 1
            let ask = macAsk
            if isQuietTest {
                fakeMacPrompt { [weak self] ok in self?.answerWaiting(ok) }
            } else {
                locationManager().requestWhenInUseAuthorization()
            }
            // If macOS never answers (no prompt appeared), don't leave the page waiting on Birch for ever.
            DispatchQueue.main.asyncAfter(deadline: .now() + 120) { [weak self] in
                if self?.macAsk == ask { self?.answerWaiting(false) }
            }
        default:
            done(true)
        }
    }

    /// Answers waiting on macOS's location prompt (`prepare`).
    private var waitingForMac: [(Bool) -> Void] = []
    private var macAsk = 0

    private func answerWaiting(_ ok: Bool) {
        let waiting = waitingForMac
        waitingForMac = []
        macAsk += 1
        locationLog.log("macOS answered \(ok ? "allow" : "no answer or refused", privacy: .public)")
        if !ok && !waiting.isEmpty { Engine.shared.warnMacLocationOff() }
        waiting.forEach { $0(ok) }
    }

    private func locationManager() -> CLLocationManager {
        if let manager { return manager }
        let lm = CLLocationManager()
        lm.delegate = self
        manager = lm
        return lm
    }

    // MARK: Test stand-in for macOS's own answer

    /// Tests never ask macOS. `SORREL_FAKE_MACOS_LOCATION=ask:<seconds>[:no]` plays macOS's one-time "Allow Birch
    /// to use your location?" being answered (yes unless `:no`) that many seconds after it shows; `off` = macOS
    /// already refused Birch. Unset = macOS already allows Birch.
    private lazy var fakeMac: [String] = (ProcessInfo.processInfo.environment["SORREL_FAKE_MACOS_LOCATION"] ?? "")
        .split(separator: ":").map(String.init)
    private lazy var fakeMacStatus: CLAuthorizationStatus = {
        switch fakeMac.first { case "ask": return .notDetermined; case "off": return .denied; default: return .authorizedAlways }
    }()
    /// Test runs: how many times the stand-in macOS prompt was shown.
    private(set) var fakeMacPrompts = 0

    private func fakeMacPrompt(_ done: @escaping (Bool) -> Void) {
        fakeMacPrompts += 1
        let delay = fakeMac.count > 1 ? Double(fakeMac[1]) ?? 0 : 0
        let yes = fakeMac.count < 3 || fakeMac[2] != "no"
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            self?.fakeMacStatus = yes ? .authorizedAlways : .denied
            done(yes)
        }
    }

    private func start(_ m: Ref?) {
        guard let m else { return }
        starts += 1
        if !active.contains(m) { active.append(m) }
        if isQuietTest {
            if fakeMacStatus == .notDetermined {
                // Stand-in for macOS's own prompt, still up when WebKit started the page's timeout.
                fakeMacPrompt { [weak self] ok in if ok { self?.start(m) } else { self?.fail("Location Services are off for Birch in System Settings.") } }
                starts -= 1
                return
            }
            if fakeMacStatus == .denied { fail("Location Services are off for Birch in System Settings."); return }
            let fake = ProcessInfo.processInfo.environment["SORREL_FAKE_LOCATION"]?
                .split(separator: ",").compactMap { Double($0.trimmingCharacters(in: .whitespaces)) } ?? []
            if fake.count == 2 {
                deliver(CLLocation(coordinate: .init(latitude: fake[0], longitude: fake[1]), altitude: 0,
                                   horizontalAccuracy: 20, verticalAccuracy: -1, timestamp: Date()))
            } else {
                fail("Location is not available in test runs.")
            }
            return
        }
        let lm = locationManager()
        lm.desiredAccuracy = highAccuracy ? kCLLocationAccuracyBest : kCLLocationAccuracyHundredMeters
        locationLog.log("WebKit started; macOS status \(lm.authorizationStatus.rawValue, privacy: .public)")
        switch lm.authorizationStatus {
        case .denied, .restricted:
            fail("Location Services are off for Birch in System Settings.")
            Engine.shared.warnMacLocationOff()
            return
        case .notDetermined:
            // macOS asks once whether Birch may use location at all (after the site was allowed in Birch).
            lm.requestWhenInUseAuthorization()
        default:
            break
        }
        if let last = lastPosition, -last.timestamp.timeIntervalSinceNow < 60 { deliver(last) }
        lm.startUpdatingLocation()
    }

    private func stop(_ m: Ref?) {
        stops += 1
        active.removeAll { $0 == m }
        if active.isEmpty { manager?.stopUpdatingLocation() }
    }

    private func setHighAccuracy(_ on: Bool) {
        highAccuracy = on
        manager?.desiredAccuracy = on ? kCLLocationAccuracyBest : kCLLocationAccuracyHundredMeters
    }

    private func deliver(_ loc: CLLocation) {
        guard let api else { return }
        if lastPosition == nil { locationLog.log("first position, ±\(Int(loc.horizontalAccuracy), privacy: .public) m") }
        lastPosition = loc
        let altitudeKnown = loc.verticalAccuracy >= 0
        let pos = api.makePosition(loc.timestamp.timeIntervalSince1970,
                                   loc.coordinate.latitude, loc.coordinate.longitude, max(loc.horizontalAccuracy, 0),
                                   altitudeKnown, loc.altitude, altitudeKnown, loc.verticalAccuracy,
                                   loc.course >= 0, loc.course, loc.speed >= 0, loc.speed)
        for m in active { api.didChange(m, pos) }
        api.release(pos)
    }

    private func fail(_ message: String) {
        guard let api else { return }
        locationLog.log("failed: \(message, privacy: .public)")
        let text = message.withCString { api.makeString($0) }
        for m in active { api.didFail(m, text) }
        api.release(text)
    }

    // MARK: CLLocationManagerDelegate

    func locationManager(_ manager: CLLocationManager, didUpdateLocations locations: [CLLocation]) {
        if let loc = locations.last, !active.isEmpty { deliver(loc) }
    }

    func locationManager(_ manager: CLLocationManager, didFailWithError error: Error) {
        // "Location unknown" is temporary: CoreLocation keeps trying, and the page's own timeout decides.
        locationLog.log("CoreLocation error \((error as NSError).code, privacy: .public)")
        if (error as? CLError)?.code == .locationUnknown { return }
        if !active.isEmpty { fail("Birch couldn’t determine your location.") }
    }

    func locationManagerDidChangeAuthorization(_ manager: CLLocationManager) {
        switch manager.authorizationStatus {
        case .notDetermined: break
        case .denied, .restricted: if !waitingForMac.isEmpty { answerWaiting(false) }
        default: if !waitingForMac.isEmpty { answerWaiting(true) }
        }
        guard !active.isEmpty else { return }
        switch manager.authorizationStatus {
        case .denied, .restricted:
            manager.stopUpdatingLocation()
            fail("Location Services are off for Birch in System Settings.")
            Engine.shared.warnMacLocationOff()
        case .notDetermined:
            break
        default:
            manager.startUpdatingLocation()
        }
    }
}
