// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import clsx from 'clsx';
import {findTarget, useMidiLearnStore} from '@/stores/midiLearnStore.ts';
import {sourceTag} from '@/lib/midiLearnPolicy.ts';

/**
 * Drawn inside a control's root (which must be `relative`) while MIDI learn mode is on: covers the
 * control so a click SELECTS it instead of moving it, and shows its MIDI source(s) as a badge.
 * Renders nothing outside learn mode, or for a parameter with no MIDI target.
 */
export function MidiLearnOverlay({processorName, parameterName}: {processorName: string; parameterName: string}) {
    const active = useMidiLearnStore((s) => s.active);
    const targets = useMidiLearnStore((s) => s.targets);
    const mappings = useMidiLearnStore((s) => s.map.mappings);
    const selected = useMidiLearnStore((s) => s.selected);
    const select = useMidiLearnStore((s) => s.select);
    if (!active) return null;
    const target = findTarget(targets, processorName, parameterName);
    if (!target) return null;
    const sources = mappings.filter((b) => b.target === target);
    const isSelected = selected?.processor === processorName && selected.parameter === parameterName;
    return (
        <button
            type="button"
            aria-label={`MIDI map ${processorName} ${parameterName}`}
            aria-pressed={isSelected}
            className={clsx(
                'absolute -inset-1 z-10 rounded-md border cursor-pointer transition-colors',
                // Lighter violet than the app's #610BF5: the page itself is purple, so the accent alone vanishes.
                isSelected
                    ? 'border-2 border-[#c4b5fd] bg-[#8b5cf6]/45'
                    : sources.length
                        ? 'border-2 border-[#a78bfa] bg-[#8b5cf6]/30 hover:bg-[#8b5cf6]/40'
                        : 'border-2 border-dashed border-[#a78bfa]/70 bg-[#8b5cf6]/15 hover:bg-[#8b5cf6]/30',
            )}
            // Stop here: the control under it must not start a drag, toggle, reset or fold its module.
            onPointerDown={(e) => e.stopPropagation()}
            onDoubleClick={(e) => e.stopPropagation()}
            onClick={(e) => {
                e.stopPropagation();
                select({processor: processorName, parameter: parameterName, target, el: e.currentTarget});
            }}
        >
            {sources.length > 0 && (
                <span className="absolute -top-2 right-0 rounded bg-[#610BF5] px-1 font-mono text-[10px] leading-4 text-white">
                    {sourceTag(sources[0].source)}{sources.length > 1 ? ` +${sources.length - 1}` : ''}
                </span>
            )}
        </button>
    );
}
