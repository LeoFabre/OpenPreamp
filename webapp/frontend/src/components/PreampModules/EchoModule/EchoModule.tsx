// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import NexusModule from "@/components/PreampModules/NexusModule.tsx";
import {DrawerDialog} from "@/components/DrawerDialog.tsx";
import {Settings} from "lucide-react";
import {EchoContents} from "@/components/PreampModules/EchoModule/EchoContents.tsx";
import {EchoSettingsContents} from "@/components/PreampModules/EchoModule/EchoSettingsContents.tsx";

export function EchoModule() {
    return <NexusModule
        moduleName={"Dubwize Echo"}
        titleBarChildren={
            <DrawerDialog
                buttonIcon={<Settings/>}
                buttonTooltip={'Echo settings'}
                forceDialog
            >
                <EchoSettingsContents/>
            </DrawerDialog>
        }
    >
        <EchoContents/>
    </NexusModule>;
}
