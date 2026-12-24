// SPDX-License-Identifier: GPL-3.0-or-later
import AppKit
import Virtualization

final class Launcher: NSObject, NSApplicationDelegate, NSWindowDelegate {
    private let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 536, height: 390),
                                  styleMask: [.titled, .closable, .miniaturizable],
                                  backing: .buffered, defer: false)
    private let picker = NSPopUpButton()
    private let sizes = NSPopUpButton()
    private let languages = NSPopUpButton()
    private let folder = NSButton(title: "选择目录…", target: nil, action: nil)
    private let folderName = NSTextField(labelWithString: "")
    private let hint = NSTextField(wrappingLabelWithString: "")
    private let modes: [Mode] = [.original, .tools, .battle, .river]
    private var session: Session?
    private var options: Options
    private var launcher: NSView?
    private var shouldQuit = false
    private var forceQuit = false
    private var spinner: NSProgressIndicator?

    init(_ initial: Options) {
        options = initial
        super.init()
    }

    func applicationDidFinishLaunching(_ note: Notification) {
        let menu = NSMenu()
        let app = NSMenu()
        app.addItem(withTitle: "关于 RA2", action: #selector(NSApplication.orderFrontStandardAboutPanel(_:)),
                    keyEquivalent: "")
        app.addItem(.separator())
        app.addItem(withTitle: "退出 RA2", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        let appItem = NSMenuItem()
        appItem.submenu = app
        menu.addItem(appItem)
        let view = NSMenu(title: "显示")
        let fullscreen = view.addItem(withTitle: "切换全屏", action: #selector(NSWindow.toggleFullScreen(_:)),
                                      keyEquivalent: "f")
        fullscreen.keyEquivalentModifierMask = [.command, .control]
        let viewItem = NSMenuItem()
        viewItem.submenu = view
        menu.addItem(viewItem)
        NSApp.mainMenu = menu
        window.title = "RA2"
        window.delegate = self
        window.isReleasedWhenClosed = false
        makeLauncher()
        if options.startImmediately && !NSEvent.modifierFlags.contains(.option) {
            window.contentView = launcher
            start()
        }
        if session == nil { showLauncher() }
        NSApp.activate(ignoringOtherApps: true)
    }

    private func makeLauncher() {
        let body = NSView()
        let title = NSTextField(labelWithString: "RA2")
        title.font = .systemFont(ofSize: 30, weight: .bold)
        let subtitle = NSTextField(labelWithString: "选择启动方式和游戏分辨率。")
        subtitle.textColor = .secondaryLabelColor
        let heading = NSStackView(views: [title, subtitle])
        heading.orientation = .vertical
        heading.alignment = .leading
        heading.spacing = 3
        let icon = NSImageView(image: NSApp.applicationIconImage)
        icon.imageScaling = .scaleProportionallyUpOrDown
        let header = NSStackView(views: [icon, heading])
        header.spacing = 14
        icon.widthAnchor.constraint(equalToConstant: 68).isActive = true
        icon.heightAnchor.constraint(equalToConstant: 68).isActive = true
        picker.addItems(withTitles: ["原版游戏", "演练与素材工具", "基地对战", "河谷演练"])
        picker.target = self
        picker.action = #selector(updateMode)
        picker.selectItem(at: modes.firstIndex(of: options.mode) ?? 0)
        sizes.addItems(withTitles: Options.sizes.map { "\($0.0) × \($0.1)" })
        let prefs = UserDefaults.standard
        sizes.selectItem(at: min(max(prefs.object(forKey: "resolution") as? Int ?? 1, 0), Options.sizes.count - 1))
        languages.addItems(withTitles: ["简体中文", "English"])
        languages.selectItem(at: (prefs.string(forKey: "language") ?? options.language) == "zh" ? 0 : 1)
        folder.target = self
        folder.action = #selector(chooseFolder)
        if options.media == nil, let last = prefs.url(forKey: "media"), Options.containsExpansion(last) {
            options.media = last
        }
        folderName.lineBreakMode = .byTruncatingMiddle
        folderName.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let chooser = NSStackView(views: [folderName, folder])
        chooser.spacing = 10
        let grid = NSGridView(views: [
            [NSTextField(labelWithString: "启动方式"), picker],
            [NSTextField(labelWithString: "游戏目录"), chooser],
            [NSTextField(labelWithString: "分辨率"), sizes],
            [NSTextField(labelWithString: "工具语言"), languages],
        ])
        grid.xPlacement = .fill
        grid.yPlacement = .center
        grid.column(at: 0).xPlacement = .trailing
        grid.column(at: 0).width = 74
        grid.columnSpacing = 16
        grid.rowSpacing = 12
        hint.textColor = .secondaryLabelColor
        hint.font = .systemFont(ofSize: 12)
        hint.preferredMaxLayoutWidth = 466
        let saves = NSButton(title: "打开存档目录", target: self, action: #selector(showSaves))
        let launch = NSButton(title: "开始游戏", target: self, action: #selector(start))
        launch.keyEquivalent = "\r"
        launch.widthAnchor.constraint(equalToConstant: 108).isActive = true
        let buttons = NSStackView(views: [saves, NSView(), launch])
        let stack = NSStackView(views: [header, grid, hint, NSBox.separator(), buttons])
        stack.spacing = 18
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.translatesAutoresizingMaskIntoConstraints = false
        body.addSubview(stack)
        for row in stack.arrangedSubviews { row.widthAnchor.constraint(equalTo: stack.widthAnchor).isActive = true }
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: body.topAnchor, constant: 24),
            stack.leadingAnchor.constraint(equalTo: body.leadingAnchor, constant: 30),
            stack.trailingAnchor.constraint(equalTo: body.trailingAnchor, constant: -30),
            stack.bottomAnchor.constraint(equalTo: body.bottomAnchor, constant: -24),
        ])
        launcher = body
        updateMode()
    }

    private func showLauncher() {
        window.styleMask = [.titled, .closable, .miniaturizable]
        window.contentAspectRatio = .zero
        window.contentMinSize = .zero
        window.contentView = launcher
        window.title = "RA2"
        window.setContentSize(NSSize(width: 536, height: 374))
        window.center()
        window.makeKeyAndOrderFront(nil)
    }

    @objc private func updateMode() {
        options.mode = modes[picker.indexOfSelectedItem]
        folder.isEnabled = options.mode.usesMedia
        let path = options.mode.usesMedia ? options.media?.path : nil
        if options.mode.usesMedia, let selected = options.media, selected == Options.bundledMedia {
            folderName.stringValue = "使用应用内的原版文件"
        } else {
            folderName.stringValue = path ?? (options.mode.usesMedia ? "尚未选择" : "使用随包示例")
        }
        folderName.toolTip = path
        if options.mode.usesMedia {
            hint.stringValue = options.media == nil
                ? "请选择含有 RA2MD.MIX 的《尤里的复仇》安装目录。选好后，下次打开应用会直接进入原版游戏。"
                : "游戏使用原版界面和语言。启动时按住 Option 键可返回这里。按 ⌃⌘F 切换全屏。"
        } else {
            hint.stringValue = "演练使用项目示例素材，与原版游戏分开。按 ⌃⌘F 切换全屏。"
        }
    }

    @objc private func chooseFolder() {
        let dialog = NSOpenPanel()
        dialog.canChooseDirectories = true
        dialog.canChooseFiles = false
        dialog.allowsMultipleSelection = false
        dialog.prompt = "选择游戏目录"
        if dialog.runModal() == .OK {
            options.media = dialog.url
            updateMode()
        }
    }

    @objc private func showSaves() {
        do {
            try FileManager.default.createDirectory(at: Session.saveDirectory, withIntermediateDirectories: true)
            NSWorkspace.shared.open(Session.saveDirectory)
        } catch { NSAlert(error: error).runModal() }
    }

    @objc private func start() {
        guard session == nil else { return }
        if options.mode.usesMedia && options.media == nil {
            chooseFolder()
            if options.media == nil { return }
        }
        options.language = languages.indexOfSelectedItem == 0 ? "zh" : "en"
        options.size = Options.sizes[sizes.indexOfSelectedItem]
        do {
            let game = try Session(options)
            session = game
            let prefs = UserDefaults.standard
            prefs.set(options.language, forKey: "language")
            prefs.set(sizes.indexOfSelectedItem, forKey: "resolution")
            let screen = VZVirtualMachineView()
            screen.virtualMachine = game.vm
            screen.capturesSystemKeys = false
            let indicator = NSProgressIndicator()
            indicator.style = .spinning
            indicator.isIndeterminate = true
            indicator.translatesAutoresizingMaskIntoConstraints = false
            screen.addSubview(indicator)
            indicator.centerXAnchor.constraint(equalTo: screen.centerXAnchor).isActive = true
            indicator.centerYAnchor.constraint(equalTo: screen.centerYAnchor).isActive = true
            indicator.startAnimation(nil)
            spinner = indicator
            window.styleMask.insert(.resizable)
            window.title = "RA2 · 正在启动…"
            window.contentView = screen
            let w = CGFloat(options.size.0), h = CGFloat(options.size.1)
            let room = window.screen?.visibleFrame.size ?? NSSize(width: w, height: h)
            let scale = min(1, (room.width - 48) / w, (room.height - 80) / h)
            window.setContentSize(NSSize(width: w * scale, height: h * scale))
            window.contentAspectRatio = NSSize(width: w, height: h)
            window.center()
            window.makeKeyAndOrderFront(nil)
            window.makeFirstResponder(screen)
            game.didStart = { [weak self] in
                guard let self = self else { return }
                if self.options.mode == .original && !self.options.usesBundledMedia {
                    prefs.set(self.options.media, forKey: "media")
                }
                self.spinner?.removeFromSuperview()
                self.window.title = "RA2"
            }
            game.didFinish = { [weak self] code, detail in
                guard let self = self else { return }
                self.spinner = nil
                self.session = nil
                if code != 0 && self.options.mode == .original && !self.options.usesBundledMedia &&
                    self.options.media == prefs.url(forKey: "media") {
                    prefs.removeObject(forKey: "media")
                }
                if self.shouldQuit {
                    self.forceQuit = true
                    NSApp.terminate(nil)
                    return
                }
                if self.window.styleMask.contains(.fullScreen) {
                    self.window.toggleFullScreen(nil)
                } else {
                    self.showLauncher()
                }
                if code != 0 {
                    let alert = NSAlert()
                    alert.messageText = "无法完成本次运行"
                    alert.informativeText = String(detail.suffix(700))
                    alert.runModal()
                }
            }
            game.start()
        } catch { NSAlert(error: error).runModal() }
    }

    func windowDidExitFullScreen(_ notification: Notification) {
        if session == nil { showLauncher() }
    }

    private func confirmStop(quitting: Bool) {
        let alert = NSAlert()
        alert.messageText = "要结束正在运行的游戏吗？"
        alert.informativeText = "未保存的进度会丢失。可以返回游戏，存档后再退出。"
        alert.addButton(withTitle: "返回游戏")
        alert.addButton(withTitle: "结束游戏")
        if alert.runModal() == .alertSecondButtonReturn {
            shouldQuit = quitting
            session?.stop()
        }
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        if session != nil { confirmStop(quitting: false); return false }
        return true
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if forceQuit || session == nil { return .terminateNow }
        confirmStop(quitting: true)
        return .terminateCancel
    }
}

private extension NSBox {
    static func separator() -> NSBox {
        let box = NSBox()
        box.boxType = .separator
        return box
    }
}
