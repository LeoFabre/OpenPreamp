// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import InputControls from '@/components/PreampModules/MainModule/InputControls.tsx';
import FxReturnsColumn from '@/components/PreampModules/MainModule/FxReturnsColumn.tsx';
import OutputControls from '@/components/PreampModules/MainModule/OutputControls.tsx';
import {MosesControls} from '@/components/PreampModules/MainModule/MosesControls.tsx';
import {EqualizerContents} from '@/components/PreampModules/EqualizerModule/EqualizerContents.tsx';

export function MainModuleContents() {
    return (
        <div
            className={
                'grid w-full gap-4 md:gap-6 items-start ' +
                "[grid-template-areas:'inputsfx'_'moses'_'eq'] " +
                "xl:grid-cols-[auto_minmax(0,1fr)] " +
                "xl:[grid-template-areas:'inputsfx_eq'_'inputsfx_moses']"
            }
        >
            {/* Inputs + FX returns.
                The "Gain meters: PRE/POST" toggle and the feedback-killer enables
                moved into the Main Module settings gear (Meters / Feedback killer
                tabs) on 2026-07-22, alongside crossover and limiters — see
                MainModuleSettings.tsx. */}
            <div className="[grid-area:inputsfx] flex flex-col items-center gap-3">
                <div className="flex flex-row flex-wrap justify-center items-start gap-4 lg:gap-6">
                    <InputControls trackName={'input_a'} label={'Input A'}/>
                    <InputControls trackName={'input_b'} label={'Input B'}/>
                    <InputControls trackName={'input_c'} label={'Input C'}/>
                    <InputControls trackName={'input_d'} label={'Input D'}/>
                    <FxReturnsColumn/>
                </div>
            </div>

            {/* Moses 4 bands, then the two hardware outputs under them, as on the faceplate.
                Master and Booth both derive from the same post-limiter bus, each at its own
                gain behind its own limiter + soft clip: Booth is not a clone of Master. */}
            <div className="[grid-area:moses] min-w-0 flex flex-col items-center gap-4">
                <MosesControls/>
                <OutputControls/>
            </div>

            {/* 13-band graphic EQ — always visible */}
            <div className="[grid-area:eq] min-w-0">
                <EqualizerContents/>
            </div>
        </div>
    );
}
