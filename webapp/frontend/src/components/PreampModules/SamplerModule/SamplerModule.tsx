// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import NexusModule from "@/components/PreampModules/NexusModule.tsx";
import {DrawerDialog} from "@/components/DrawerDialog.tsx";
import {Music} from "lucide-react";
import {
    SamplerSettingsContents
} from "@/components/PreampModules/SamplerModule/SamplerSettings/SamplerSettingsContents.tsx";
import {SamplerContents} from "@/components/PreampModules/SamplerModule/SamplerContents.tsx";

export function SamplerModule() {
    return <NexusModule
        moduleName={"Sampler"}
        titleBarChildren={
            <DrawerDialog
                buttonIcon={<Music/>}
                buttonTooltip={'Manage samples'}
                forceDialog
            >
                <SamplerSettingsContents/>
            </DrawerDialog>
        }
    >
        <SamplerContents/>
    </NexusModule>;
}