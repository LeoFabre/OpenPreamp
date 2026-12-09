// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';

export const ECHO_TRACK_NAME = 'echo';
export const ECHO_PROC_NAME = 'dubwize';

/** Thin section header rule + label, matching the JUCE SectionHeader bar. `hidden` keeps its
 *  height but draws nothing, for a bare group that must line up with titled ones. */
export function SectionHeader({label, hidden}: {label: string; hidden?: boolean}) {
    return (
        <div className={`flex items-center w-full gap-2 text-foreground/50 select-none ${hidden ? 'invisible' : ''}`} aria-hidden={hidden}>
            <span className="h-px flex-1 bg-border"/>
            <span className="text-[9px] font-bold uppercase tracking-widest whitespace-nowrap">
                {label}
            </span>
            <span className="h-px flex-1 bg-border"/>
        </div>
    );
}

/** A bordered section card wrapping a header + its controls. `bare`: no border, no visible
 *  title, same box: loose controls next to titled sections then share their baseline. */
export function Section({label, children, className, bare}: {
    label: string;
    children: React.ReactNode;
    className?: string;
    bare?: boolean;
}) {
    return (
        <div className={`flex flex-col items-center gap-2 rounded-md border ${bare ? 'border-transparent px-0' : 'border-border/40 px-3'} py-2 ${className ?? ''}`}>
            <SectionHeader label={label} hidden={bare}/>
            {children}
        </div>
    );
}

/** Fixed-width cell for a small knob, so a row's spacing does not follow its labels' lengths. */
export function KnobCell({children}: {children: React.ReactNode}) {
    return <div className="flex w-[4.5rem] justify-center [&_*]:whitespace-nowrap">{children}</div>;
}

export function EchoKnob({label, parameterName, size = 'small', steps}: {
    label: string;
    parameterName: string;
    size?: React.ComponentProps<typeof ParameterKnob>['size'];
    steps?: number;
}) {
    return (
        <ParameterKnob
            trackName={ECHO_TRACK_NAME}
            processorName={ECHO_PROC_NAME}
            theme={'stone'}
            label={label}
            parameterName={parameterName}
            size={size}
            steps={steps}
        />
    );
}
