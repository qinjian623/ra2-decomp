// SPDX-License-Identifier: GPL-3.0-or-later
import AppKit

func parse(_ args: [String]) throws -> Options {
    var options = Options()
    var it = args.makeIterator()
    while let arg = it.next() {
        switch arg {
        case "--self-test": options.mode = .test
        case "--check-original": options.mode = .originalTest
        case "--check-install": options.mode = .check
        case "--launcher": options.showLauncher = true
        case "--game-dir":
            guard let dir = it.next() else { throw LaunchError("--game-dir requires a directory") }
            options.media = URL(fileURLWithPath: dir, isDirectory: true)
            if !options.mode.diagnostic { options.mode = .original }
        case "--help", "-h":
            print("RA2 [--game-dir DIR] [--launcher | --check-install | --check-original | --self-test]")
            exit(0)
        default:
            if !arg.hasPrefix("-psn_") { throw LaunchError("Unknown option: " + arg) }
        }
    }
    if options.mode == .test && options.media != nil { options.mode = .originalTest }
    return options
}

do {
    let options = try parse(Array(CommandLine.arguments.dropFirst()))
    if options.mode.diagnostic {
        let session = try Session(options)
        session.didFinish = { code, message in
            if code != 0 { fputs(message + "\n", stderr) }
            else { print("RA2 Mac: \(options.mode.rawValue) OK") }
            exit(code)
        }
        session.start()
        withExtendedLifetime(session) { RunLoop.main.run() }
        exit(1)
    }
    let app = NSApplication.shared
    let launcher = Launcher(options)
    app.delegate = launcher
    app.setActivationPolicy(.regular)
    withExtendedLifetime(launcher) { app.run() }
} catch {
    fputs("RA2: " + error.localizedDescription + "\n", stderr)
    exit(1)
}
