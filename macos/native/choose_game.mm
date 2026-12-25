// SPDX-License-Identifier: GPL-3.0-or-later
#import <AppKit/AppKit.h>
#include "find_game.h"

std::filesystem::path ra2::mac::choose_game(bool retry)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        const bool zh = [[NSLocale preferredLanguages].firstObject hasPrefix:@"zh"];
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.title = zh ? @"选择游戏安装目录" : @"Choose your game folder";
        panel.prompt = zh ? @"使用此目录" : @"Use Folder";
        if (retry) {
            panel.message = zh
                ? @"未找到完整的 Steam 1.001 安装文件。请选择包含 GAMEMD.EXE、RA2.MIX 和 RA2MD.MIX 的目录。"
                : @"This folder does not contain a complete Steam 1.001 installation. Choose the folder containing GAMEMD.EXE, RA2.MIX and RA2MD.MIX.";
        } else {
            panel.message = zh
                ? @"请选择你自己的 Steam 1.001 游戏目录。应用会记住这个位置，无需复制文件。"
                : @"Choose your Steam 1.001 game folder. The app will remember its location and leave the files in place.";
        }
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.canCreateDirectories = NO;
        panel.allowsMultipleSelection = NO;
        panel.resolvesAliases = YES;
        panel.treatsFilePackagesAsDirectories = YES;
        if ([panel runModal] != NSModalResponseOK) return {};
        const char* path = panel.URL.fileSystemRepresentation;
        return path ? std::filesystem::path(path) : std::filesystem::path();
    }
}
