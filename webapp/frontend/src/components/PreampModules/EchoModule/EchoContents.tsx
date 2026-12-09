// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {Separator} from '@/components/ui/separator.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import {ParameterArcadeButton} from '@/components/controls/buttons/ParameterArcadeButton.tsx';
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {ModuleInputs, SEND_SLOTS} from "@/components/PreampModules/ModuleInputs.tsx";
import {EchoDelayLed} from './EchoDelayLed.tsx';
import {setParam} from '@/lib/sushi.ts';
import {makeKey, useParamStore} from '@/stores/paramStore.ts';
import {ECHO_TRACK_NAME, ECHO_PROC_NAME, Section, EchoKnob} from './EchoShared.tsx';

// Tap-tempo handler, JUCE TapTempoHandler parity: each press records a timestamp;
// >3 s gap resets the sequence; the delay interval is the average of up to 8 taps
// (clamped 1..2000 ms); a tap captures the current Time knob as the snapshot and
// auto-enables tap tempo; HOLDING the button >500 ms disables tap tempo so the
// delay time reverts to the Time knob (time × beatMult). The engine derives the
// effective delay time from Tap Interval / Snapshot / Enabled + Beat Multiply.
//
// JUCE parity note: the original handler checks the hold duration every block, so
// the reset fires WHILE the button is still held — not on release. We mirror that
// with a 500 ms timer armed on press-down and cancelled on release; a release
// before it elapses is just a normal tap.
const TAP_TIMEOUT_MS = 3000, TAP_LONGPRESS_MS = 500, TAP_MAX = 8;
function useTapTempo() {
    const taps = React.useRef<number[]>([]);
    const longPressTimer = React.useRef<number | null>(null);
    const set = (p: string, v: number) => setParam(ECHO_TRACK_NAME, ECHO_PROC_NAME, p, v);

    const clearLongPress = () => {
        if (longPressTimer.current !== null) {
            window.clearTimeout(longPressTimer.current);
            longPressTimer.current = null;
        }
    };

    const onTapStart = () => {
        const now = performance.now();
        const t = taps.current;
        if (t.length && now - t[t.length - 1] > TAP_TIMEOUT_MS) t.length = 0;
        t.push(now);
        if (t.length > TAP_MAX) t.shift();
        if (t.length >= 2) {
            const interval = (t[t.length - 1] - t[0]) / (t.length - 1);
            const clamped = Math.min(2000, Math.max(1, interval));
            set('Tap Interval', (clamped - 1) / 1999);
            const timeNorm = useParamStore.getState().values[makeKey(ECHO_TRACK_NAME, ECHO_PROC_NAME, 'Time')]?.v01 ?? 0;
            set('Tap Time Snapshot', timeNorm);
            set('Tap Tempo Enabled', 1);
        }
        // Arm the hold-to-reset: if the button is still down after 500 ms, disable
        // tap tempo (time reverts to the Time knob) — fired DURING the hold.
        clearLongPress();
        longPressTimer.current = window.setTimeout(() => {
            longPressTimer.current = null;
            taps.current.length = 0;
            set('Tap Tempo Enabled', 0);
        }, TAP_LONGPRESS_MS);
    };

    const onTapEnd = () => {
        clearLongPress(); // released before the hold elapsed → it was a normal tap
    };

    React.useEffect(() => clearLongPress, []); // cancel any pending timer on unmount
    return {onTapStart, onTapEnd};
}

// ─────────────────────────────────────────────────────────────────────────
// Layout of the Dubwize Echo's new RE-201 + HACKBOX face (DubwizeEcho repo,
// docs/superpowers/specs/2026-10-29-faceplate-ui-design.md, Leo 2026-11-30: "probably what the
// hardware will do too"). It reads in signal order:
//   Tape (Drive, Age, Comp, Tape/Digital) → Time (Time 1, Beat Multiply, Time 2, Link under them)
//   → Filter (Low Cut, High Cut) over the regeneration (Feedback, Ping-Pong, Cross Feed)
//   → bottom strip: Hold, Tap Tempo, Level, Echo on/off.
// The HACKBOX's playable part follows: Decimation and Modulation. What the plug-in puts on its
// LCD pages (filter resonances, mod wave, bias, routing) lives in the Settings modal.
// ─────────────────────────────────────────────────────────────────────────
function Strip({label, children}: {label: string; children: React.ReactNode}) {
    return (
        <div className="flex flex-col items-center justify-center gap-1 rounded-md border border-border/40 bg-white/[0.02] px-3 py-2 min-w-[5.5rem]">
            <span className="text-[9px] font-bold uppercase tracking-widest text-foreground/50 select-none">{label}</span>
            {children}
        </div>
    );
}

export function EchoContents() {
    const tap = useTapTempo();
    return (
        <div className={"flex flex-col lg:flex-row"}>
            <ModuleInputs slot={SEND_SLOTS.echo}/>
            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-8">
                <Separator orientation={"vertical"}/>
            </div>

            <div className="flex flex-col w-full min-w-0 items-center gap-3">
                {/* ── The machine: Tape · Time · Filter/regeneration ── */}
                <div className="flex flex-row flex-wrap justify-center items-stretch gap-3 w-full">
                    <Section label="Tape">
                        <div className="flex flex-row flex-nowrap items-center gap-3">
                            <EchoKnob label={'Drive'} parameterName={'Tape Drive'}/>
                            <EchoKnob label={'Age'} parameterName={'Tape Age'}/>
                            <EchoKnob label={'Comp'} parameterName={'Tape Comp'}/>
                        </div>
                        <ParameterSwitch
                            label={'Digital'}
                            offLabel={'Tape'}
                            trackName={ECHO_TRACK_NAME}
                            processorName={ECHO_PROC_NAME}
                            parameterName={'Tone Type'}
                        />
                    </Section>

                    <Section label="Time">
                        <div className="flex flex-row flex-nowrap items-center gap-3">
                            <div className={'relative'}>
                                <EchoKnob label={'Time 1'} parameterName={'Time'}/>
                                <EchoDelayLed line={1} className={'absolute top-0.5 -right-2'}/>
                            </div>
                            <EchoKnob label={'Beat Multiply'} parameterName={'Beat Multiply'} size={'large'} steps={9}/>
                            <div className={'relative'}>
                                <EchoKnob label={'Time 2'} parameterName={'Time 2'}/>
                                <EchoDelayLed line={2} className={'absolute top-0.5 -right-2'}/>
                            </div>
                        </div>
                        {/* The printed bridge under the three knobs, Link in its middle. */}
                        <div className="flex flex-row items-center w-full gap-2">
                            <span className="h-px flex-1 bg-border"/>
                            <ParameterSwitch
                                label={'Link'}
                                trackName={ECHO_TRACK_NAME}
                                processorName={ECHO_PROC_NAME}
                                parameterName={'Time Link'}
                            />
                            <span className="h-px flex-1 bg-border"/>
                        </div>
                    </Section>

                    <Section label="Filter">
                        <div className="flex flex-row flex-nowrap items-center gap-3 rounded-md bg-black/25 px-2 py-1">
                            <EchoKnob label={'Low Cut'} parameterName={'LowCut Freq'}/>
                            <EchoKnob label={'High Cut'} parameterName={'HighCut Freq'}/>
                        </div>
                        <div className="flex flex-row flex-nowrap items-center gap-3">
                            <EchoKnob label={'Feedback'} parameterName={'Feedback'}/>
                            <EchoKnob label={'Ping-Pong'} parameterName={'Ping Pong'}/>
                            <EchoKnob label={'Cross Feed'} parameterName={'Cross Feed'}/>
                        </div>
                    </Section>
                </div>

                {/* ── Bottom strip, then the HACKBOX's playable regions ── */}
                <div className="flex flex-row flex-wrap justify-center items-stretch gap-3 w-full">
                    <Strip label="Hold">
                        <ParameterArcadeButton
                            caption={''}
                            label={'HOLD'}
                            labelEngaged={'HOLD'}
                            color={'amber'}
                            mode={'latch'}
                            className={'w-11 h-11 text-[10px]'}
                            trackName={ECHO_TRACK_NAME}
                            processorName={ECHO_PROC_NAME}
                            parameterName={'Hold'}
                        />
                    </Strip>
                    <Strip label="Tap Tempo">
                        <ParameterArcadeButton
                            caption={''}
                            label={'TAP'}
                            color={'red'}
                            mode={'momentary'}
                            className={'w-11 h-11 text-[10px]'}
                            trackName={ECHO_TRACK_NAME}
                            processorName={ECHO_PROC_NAME}
                            parameterName={'Tap Tempo Button'}
                            onPressStart={tap.onTapStart}
                            onPressEnd={tap.onTapEnd}
                        />
                    </Strip>
                    <Strip label="Level">
                        <ParameterKnob
                            trackName={ECHO_TRACK_NAME}
                            label={''}
                            theme={'green'}
                            processorName={'echo_strip'}
                            parameterName={'Gain'}
                            size={'small'}
                        />
                    </Strip>
                    <Strip label="Echo">
                        <ParameterSwitch
                            label={'On'}
                            trackName={ECHO_TRACK_NAME}
                            processorName={ECHO_PROC_NAME}
                            parameterName={'Delay Enabled'}
                            isVertical
                        />
                    </Strip>

                    <Section label="Decimation">
                        {/* Gates Erosion AND Stereo: both are inert while it is off. */}
                        <div className="flex flex-row flex-nowrap items-center gap-3">
                            <ParameterSwitch
                                label={'On'}
                                trackName={ECHO_TRACK_NAME}
                                processorName={ECHO_PROC_NAME}
                                parameterName={'Decimation Enabled'}
                                isVertical
                            />
                            <EchoKnob label={'Erosion'} parameterName={'Bit Crush'}/>
                            <EchoKnob label={'Stereo'} parameterName={'Stereo Spread'}/>
                        </div>
                    </Section>
                    <Section label="Modulation">
                        <div className="flex flex-row flex-nowrap items-center gap-3">
                            <ParameterSwitch
                                label={'On'}
                                trackName={ECHO_TRACK_NAME}
                                processorName={ECHO_PROC_NAME}
                                parameterName={'Mod Enabled'}
                                isVertical
                            />
                            <EchoKnob label={'Rate'} parameterName={'Mod Rate'}/>
                            <EchoKnob label={'Depth'} parameterName={'Mod Depth'}/>
                        </div>
                    </Section>
                </div>
            </div>
        </div>
    )
}
