// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// What each module id renders (App.tsx maps the visible ones, in the user's order).
import type {ReactNode} from 'react';
import NexusModule from '@/components/PreampModules/NexusModule.tsx';
import {EchoModule} from '@/components/PreampModules/EchoModule/EchoModule.tsx';
import {SubRoarContents} from '@/components/PreampModules/SubRoarModule/SubRoarModule.tsx';
import {ReverbContents} from '@/components/PreampModules/ReverbModule/ReverbContents.tsx';
import {GrainDelayContents} from '@/components/PreampModules/GrainDelayModule/GrainDelayContents.tsx';
import {BigKnobContents} from '@/components/PreampModules/BigKnobModule/BigKnobContents.tsx';
import {MainModule} from '@/components/PreampModules/MainModule/MainModule.tsx';
import {ParametricEqContents} from '@/components/PreampModules/ParametricEqModule/ParametricEqContents.tsx';
import {SamplerModule} from '@/components/PreampModules/SamplerModule/SamplerModule.tsx';
import {SirenModule} from '@/components/PreampModules/SirenModule/SirenModule.tsx';
import {MODULE_LABELS, type ModuleId} from '@/lib/moduleIds';

export const MODULES: Record<ModuleId, () => ReactNode> = {
    'sampler': () => <SamplerModule/>,
    'siren': () => <SirenModule/>,
    'main': () => <MainModule/>,
    'parametric-eq': () => <NexusModule moduleName={MODULE_LABELS['parametric-eq']}><ParametricEqContents/></NexusModule>,
    'bigknob': () => <NexusModule moduleName={MODULE_LABELS['bigknob']}><BigKnobContents/></NexusModule>,
    'echo': () => <EchoModule/>,
    'subroar': () => <NexusModule moduleName={MODULE_LABELS['subroar']}><SubRoarContents/></NexusModule>,
    'reverb': () => <NexusModule moduleName={MODULE_LABELS['reverb']}><ReverbContents/></NexusModule>,
    'grain-delay': () => <NexusModule moduleName={MODULE_LABELS['grain-delay']}><GrainDelayContents/></NexusModule>,
};
