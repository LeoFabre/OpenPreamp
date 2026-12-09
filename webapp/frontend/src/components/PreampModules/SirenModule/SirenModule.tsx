// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import NexusModule from "@/components/PreampModules/NexusModule.tsx";
import {SirenContents} from "@/components/PreampModules/SirenModule/SirenContents.tsx";

export function SirenModule() {
    return (
        <NexusModule moduleName={"NJD Siren"}>
            <SirenContents/>
        </NexusModule>
    );
}
