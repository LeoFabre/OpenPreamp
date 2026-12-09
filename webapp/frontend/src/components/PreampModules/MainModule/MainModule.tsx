// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import NexusModule from "@/components/PreampModules/NexusModule.tsx";
import {DrawerDialog} from "@/components/DrawerDialog.tsx";
import {Settings2} from "lucide-react";
import {MainModuleSettings} from "@/components/PreampModules/MainModule/MainModuleSettings.tsx";
import {MainModuleContents} from "@/components/PreampModules/MainModule/MainModuleContents.tsx";

export function MainModule() {
    return (
        <NexusModule moduleName={"Main Module"} titleBarChildren={
            <div className="flex items-center gap-1">
                {/* One gear for every Main Module setting (2026-07-22): crossover
                    frequencies, all five limiter + soft-clip stages, the feedback
                    killer, and the gain-meter tap point — split into tabs inside
                    MainModuleSettings. Replaces the earlier separate title-bar
                    dialogs. */}
                <DrawerDialog
                    buttonIcon={<Settings2/>}
                    buttonTooltip={'Main Module settings'}
                    dialogTitle={'Main Module settings'}
                    dialogDescription={'Crossover frequencies, limiters & soft clips, feedback killer, gain-meter tap and — where the host routes — inputs & outputs.'}
                >
                    <MainModuleSettings/>
                </DrawerDialog>
            </div>
        }>
            <MainModuleContents/>
        </NexusModule>
    );
}
