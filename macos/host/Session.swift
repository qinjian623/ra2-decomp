// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Virtualization

struct LaunchError: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

enum Mode: String {
    case original, tools, battle, river, test, check
    var usesMedia: Bool { self == .original || self == .check }
    var diagnostic: Bool { self == .test || self == .check }
}

struct Options {
    var mode: Mode = .tools
    var language = Locale.preferredLanguages.first?.hasPrefix("zh") == true ? "zh" : "en"
    var media: URL?
    var size = (1280, 800)
    static let sizes = [(1024, 768), (1280, 800), (1600, 900), (1920, 1080)]
}

final class Session: NSObject, VZVirtualMachineDelegate {
    let vm: VZVirtualMachine
    private let console = Pipe()
    private let options: Options
    private let state: URL
    private var pending = Data()
    private var status: Int32?
    private var ready = false
    private var testPassed = false
    private var completed = false
    private var bootTimer: Timer?
    private var recent = [String]()
    var didStart: (() -> Void)?
    var didFinish: ((Int32, String) -> Void)?

    static var saveDirectory: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("RA2/Player", isDirectory: true)
    }

    private static func share(_ url: URL, as tag: String, readOnly: Bool) -> VZDirectorySharingDeviceConfiguration {
        let device = VZVirtioFileSystemDeviceConfiguration(tag: tag)
        device.share = VZSingleDirectoryShare(directory: VZSharedDirectory(url: url, readOnly: readOnly))
        return device
    }

    init(_ options: Options) throws {
        guard VZVirtualMachine.isSupported else {
            throw LaunchError("这台 Mac 无法启动 Apple 虚拟化。请在支持虚拟化的 Mac 上运行。")
        }
        guard let resources = Bundle.main.resourceURL else { throw LaunchError("找不到应用资源目录。") }
        let kernel = resources.appendingPathComponent("Image")
        let ramdisk = resources.appendingPathComponent("initrd")
        let fm = FileManager.default
        for path in [kernel, ramdisk] where !fm.isReadableFile(atPath: path.path) {
            throw LaunchError("缺少运行文件 \(path.lastPathComponent)，请重新解压完整的应用。")
        }
        self.options = options
        let config = VZVirtualMachineConfiguration()
        config.cpuCount = 2
        config.memorySize = 3 * 1024 * 1024 * 1024
        let boot = VZLinuxBootLoader(kernelURL: kernel)
        boot.initialRamdiskURL = ramdisk
        var args = ["rdinit=/init", "console=hvc0", "panic=-1", "quiet",
                    "ra2.mode=\(options.mode.rawValue)", "ra2.lang=\(options.language)",
                    "ra2.resolution=\(options.size.0)x\(options.size.1)"]
        state = options.mode.diagnostic
            ? fm.temporaryDirectory.appendingPathComponent("ra2-test-" + UUID().uuidString)
            : Self.saveDirectory
        if options.mode.usesMedia {
            guard let folder = options.media else { throw LaunchError("请选择游戏安装目录。") }
            let selected = folder.resolvingSymlinksInPath()
            let player = state.resolvingSymlinksInPath().standardizedFileURL.pathComponents
            let media = selected.standardizedFileURL.pathComponents
            if player.starts(with: media) || media.starts(with: player) {
                throw LaunchError("游戏目录和存档目录不能相同，也不能互相包含。")
            }
            let names = try fm.contentsOfDirectory(atPath: selected.path)
            guard names.contains(where: { $0.uppercased() == "RA2MD.MIX" }) else {
                throw LaunchError("此目录中没有 RA2MD.MIX。请选择《尤里的复仇》安装目录。")
            }
            config.directorySharingDevices.append(Self.share(selected, as: "media", readOnly: true))
            args.append("ra2.media=1")
        }
        try fm.createDirectory(at: state, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        config.directorySharingDevices.append(Self.share(state, as: "state", readOnly: false))
        boot.commandLine = args.joined(separator: " ")
        config.bootLoader = boot
        config.entropyDevices = [VZVirtioEntropyDeviceConfiguration()]
        let serial = VZVirtioConsoleDeviceSerialPortConfiguration()
        serial.attachment = VZFileHandleSerialPortAttachment(fileHandleForReading: nil,
                                                            fileHandleForWriting: console.fileHandleForWriting)
        config.serialPorts = [serial]
        let gpu = VZVirtioGraphicsDeviceConfiguration()
        gpu.scanouts = [VZVirtioGraphicsScanoutConfiguration(widthInPixels: options.size.0,
                                                             heightInPixels: options.size.1)]
        config.graphicsDevices = [gpu]
        config.keyboards = [VZUSBKeyboardConfiguration()]
        config.pointingDevices = [VZUSBScreenCoordinatePointingDeviceConfiguration()]
        let audio = VZVirtioSoundDeviceConfiguration()
        let output = VZVirtioSoundDeviceOutputStreamConfiguration()
        output.sink = VZHostAudioOutputStreamSink()
        audio.streams = [output]
        config.audioDevices = [audio]
        do {
            try config.validate()
        } catch {
            if options.mode.diagnostic { try? fm.removeItem(at: state) }
            throw error
        }
        vm = VZVirtualMachine(configuration: config)
        super.init()
        vm.delegate = self
    }

    func start() {
        console.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let bytes = handle.availableData
            if bytes.isEmpty { handle.readabilityHandler = nil; return }
            DispatchQueue.main.async { self?.receive(bytes) }
        }
        bootTimer = Timer.scheduledTimer(withTimeInterval: options.mode.diagnostic ? 420 : 90, repeats: false) {
            [weak self] _ in
            self?.stop("启动或测试超时，请检查运行日志。", status: 124)
        }
        vm.start { [weak self] result in
            if case .failure(let error) = result { self?.finish(1, error.localizedDescription) }
        }
    }

    private func receive(_ bytes: Data) {
        if options.mode.diagnostic { FileHandle.standardOutput.write(bytes) }
        pending.append(bytes)
        while let end = pending.firstIndex(of: 10) {
            let line = String(decoding: pending[..<end], as: UTF8.self)
                .trimmingCharacters(in: .whitespacesAndNewlines)
            pending.removeSubrange(...end)
            if !line.isEmpty {
                recent.append(String(line.prefix(512)))
                if recent.count > 24 { recent.removeFirst() }
            }
            if line == "RA2VM ready" {
                ready = true
                if !options.mode.diagnostic { bootTimer?.invalidate() }
                didStart?()
            } else if line == "RA2VM tested" {
                testPassed = true
            } else if line.hasPrefix("RA2VM exit ") {
                status = Int32(line.dropFirst("RA2VM exit ".count))
            }
        }
        if pending.count > 65536 { pending.removeAll(keepingCapacity: true) }
    }

    func guestDidStop(_ virtualMachine: VZVirtualMachine) {
        // The last console notification can trail the VM stop notification.
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.25) { [weak self] in
            guard let self = self else { return }
            guard let code = self.status, code == 0 else {
                self.finish(self.status ?? 1, "运行环境意外退出。")
                return
            }
            if self.options.mode == .test {
                let probe = self.state.appendingPathComponent("probe.txt")
                guard self.ready, self.testPassed, (try? Data(contentsOf: probe)) == Data("ra2-mac\n".utf8) else {
                    self.finish(1, "自测没有完成，或者存档目录没有正确写回 Mac。")
                    return
                }
            }
            self.finish(0, "")
        }
    }

    func virtualMachine(_ virtualMachine: VZVirtualMachine, didStopWithError error: Error) {
        finish(1, error.localizedDescription)
    }

    func stop(_ message: String = "", status: Int32 = 0) {
        if vm.canStop {
            vm.stop { [weak self] error in
                self?.finish(error == nil ? status : 1, error?.localizedDescription ?? message)
            }
        } else {
            finish(status, message)
        }
    }

    private func finish(_ code: Int32, _ message: String) {
        guard !completed else { return }
        completed = true
        bootTimer?.invalidate()
        console.fileHandleForReading.readabilityHandler = nil
        if options.mode.diagnostic { try? FileManager.default.removeItem(at: state) }
        let detail = code == 0 ? "" : ([message] + recent.suffix(12)).joined(separator: "\n")
        didFinish?(code, detail)
    }
}
