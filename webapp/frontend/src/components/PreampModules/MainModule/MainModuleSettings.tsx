// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {GateSettings} from '@/components/PreampModules/MainModule/GateSettings.tsx';
import {OutputVuSetting} from '@/components/PreampModules/MainModule/OutputVuSetting.tsx';
import {Tabs, TabsList, TabsTrigger, TabsContent} from '@/components/ui/tabs.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import CrossoverSettings from '@/components/PreampModules/MainModule/CrossoverSettings.tsx';
import {OutputStageSettings} from '@/components/PreampModules/MainModule/OutputStageSettings.tsx';
import {LarsenSettings} from '@/components/PreampModules/MainModule/LarsenSettings.tsx';

// Feature flag: the engine ships the Larsen killer off (ENGINE_LARSEN=0), so its tab is hidden unless built with VITE_FEATURE_LARSEN=1.
const LARSEN_FEATURE = import.meta.env.VITE_FEATURE_LARSEN === '1';

/**
 * One settings surface for the whole Main Module, tabbed:
 *   - Crossover        the Moses band crossover editor
 *   - Limiters         every limiter + soft clip in the box
 *   - Feedback killer  the Larsen (acoustic-feedback) killer for mic inputs C & D,
 *                      including its per-channel enables — the only place it is
 *                      switched on since the inline row was removed
 *   - Noise gate       the input noise gates A-D (story 2.4): enables + the five settings
 *   - Meters           gain-meter tap point (PRE / POST), moved here from the
 *                      inline row above the input strips
 * Audio-device routing (Inputs & Outputs, story 7.6) moved out to Settings › Audio
 * on 2026-12-02, next to the sound card it routes.
 * Replaces the separate title-bar dialogs (crossover / limiters / feedback
 * killer) so all of the Main Module's settings live behind a single gear.
 */
export function MainModuleSettings() {
    return (
        <Tabs defaultValue="crossover" className="h-full min-h-0 flex flex-col gap-3 p-1">
            <TabsList className="shrink-0 self-center flex-wrap h-auto max-w-full justify-center">
                <TabsTrigger value="crossover">Crossover</TabsTrigger>
                <TabsTrigger value="limiters">Limiters &amp; clips</TabsTrigger>
                {LARSEN_FEATURE && <TabsTrigger value="larsen">Feedback killer</TabsTrigger>}
                <TabsTrigger value="gate">Noise gate</TabsTrigger>
                <TabsTrigger value="meters">Meters</TabsTrigger>
            </TabsList>

            <TabsContent value="crossover" className="min-h-0 overflow-y-auto">
                <CrossoverSettings/>
            </TabsContent>

            <TabsContent value="limiters" className="min-h-0 overflow-y-auto">
                <OutputStageSettings/>
            </TabsContent>

            {LARSEN_FEATURE && <TabsContent value="larsen" className="min-h-0 overflow-y-auto">
                <LarsenSettings/>
            </TabsContent>}
            <TabsContent value="gate" className="min-h-0 overflow-y-auto">
                <GateSettings/>
            </TabsContent>

            <TabsContent value="meters" className="min-h-0 overflow-y-auto">
                <div className="flex flex-col gap-4 p-4">
                    <div className="flex flex-col gap-1">
                        <span className="text-sm font-medium">Gain meters</span>
                        <span className="text-xs opacity-60">
                            Where the input / FX gain-reduction meters tap the signal.
                            PRE reads before compression, POST reads what leaves each band.
                        </span>
                    </div>
                    <div className="flex items-center gap-2">
                        <ParameterSwitch
                            label="PRE"
                            offLabel="POST"
                            labelClassName="text-xs"
                            trackName="master"
                            processorName="master_dynamics"
                            parameterName="Meter Tap"
                        />
                    </div>
                    <OutputVuSetting/>
                </div>
            </TabsContent>

        </Tabs>
    );
}

export default MainModuleSettings;
