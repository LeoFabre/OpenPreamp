// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// One line of text sized to fill its box's width, between `min` and `max` px; under `min` it truncates,
// or, with `hideIfTooLong` (a wordmark: truncating a logo is worse than leaving it out), disappears.
//
// Made for Univox Dubplex, which is very wide (about 2.7 em per character: "Grain Delay Module" was
// 49 em, 1176 px at 24 px). No fixed size suits both "Sampler" and that, on a phone and on a desktop,
// so every title is measured once at 100 px and scaled — like the desktop launcher's Wordmark.
// The box must get its width from its parent (block, or flex-1 + min-w-0), never from this text.
//
// `group`: every FitText of a group shows the SAME size, the one its longest member fits at, so the
// module titles stay one consistent size instead of "Main" at 24 px next to "Sampler" at 12.
//
// `wrap`: a text that cannot fit on ONE line at `min` may use TWO (its best word split), rather
// than truncate — on a phone "Big Knob Filter" would need 8 px on one line, unreadable in this face.
// Only then: a text that fits on one line at `min` or more always stays on one line.
import {type ReactNode, useEffect, useId, useLayoutEffect, useRef, useState} from 'react';
import {cn} from '@/lib/utils';

type Group = { ideals: Map<string, number>; listeners: Set<() => void> };
const groups = new Map<string, Group>();
const groupOf = (name: string) => {
    let g = groups.get(name);
    if (!g) groups.set(name, g = {ideals: new Map(), listeners: new Set()});
    return g;
};
const groupIdeal = (g: Group) => Math.min(...g.ideals.values());   // Infinity when empty
const report = (g: Group, id: string, ideal: number | null) => {
    const before = groupIdeal(g);
    if (ideal === null) g.ideals.delete(id); else g.ideals.set(id, ideal);
    if (groupIdeal(g) !== before) g.listeners.forEach((l) => l());
};

/** Width at 100 px of the widest line of `words`' best split into two lines, measured on a canvas
 *  in `font` and calibrated against the DOM's own one-line width (`w100`). */
function twoLineWidth100(words: string[], font: string, w100: number): number {
    const ctx = document.createElement('canvas').getContext('2d');
    if (!ctx || words.length < 2) return w100;
    ctx.font = `100px ${font}`;
    const k = w100 / Math.max(1, ctx.measureText(words.join(' ')).width);
    let best = Infinity;
    for (let i = 1; i < words.length; i++) {
        const w = Math.max(ctx.measureText(words.slice(0, i).join(' ')).width,
                           ctx.measureText(words.slice(i).join(' ')).width);
        best = Math.min(best, w * k);
    }
    return best;
}

export function FitText({children, min, max, className, group, hideIfTooLong = false, wrap = false}: {
    children: ReactNode; min: number; max: number; className?: string; group?: string;
    hideIfTooLong?: boolean; wrap?: boolean;
}) {
    const id = useId();
    const box = useRef<HTMLSpanElement>(null);
    const text = useRef<HTMLSpanElement>(null);
    const [ownIdeal, setOwnIdeal] = useState(Infinity);       // one line
    const [twoLines, setTwoLines] = useState(false);          // `wrap`, and one line is below `min`
    const [groupMin, setGroupMin] = useState(Infinity);

    useLayoutEffect(() => {
        const b = box.current, t = text.current;
        if (!b || !t) return;
        const fit = () => {
            const shown = t.style.fontSize, ws = t.style.whiteSpace;
            t.style.fontSize = '100px';
            t.style.whiteSpace = 'nowrap';
            const w100 = t.scrollWidth;
            t.style.fontSize = shown;   // React only rewrites them when they change
            t.style.whiteSpace = ws;
            const avail = b.clientWidth;
            if (w100 <= 0 || avail <= 0) return;   // hidden (folded, display:none): keep the last measure
            const one = (100 * avail / w100) * 0.99;
            const words = (t.textContent ?? '').trim().split(/\s+/);
            const two = wrap && one < min && words.length > 1
                ? (100 * avail / twoLineWidth100(words, getComputedStyle(t).fontFamily, w100)) * 0.99
                : one;
            setOwnIdeal(one);
            setTwoLines(two > one);
            if (group) report(groupOf(group), id, Math.max(one, two));
        };
        fit();
        const ro = new ResizeObserver(fit);
        ro.observe(b);
        let live = true;
        document.fonts?.ready.then(() => live && fit());   // the first measure may use the fallback face
        return () => { live = false; ro.disconnect(); };
    }, [children, group, id, wrap, min]);

    useEffect(() => {
        if (!group) return;
        const g = groupOf(group);
        const sync = () => setGroupMin(groupIdeal(g));
        g.listeners.add(sync);
        sync();
        return () => { g.listeners.delete(sync); report(g, id, null); };
    }, [group, id]);

    const ideal = Math.min(twoLines ? Infinity : ownIdeal, groupMin);
    const size = Number.isFinite(ideal) ? Math.max(min, Math.min(max, ideal)) : max;
    const hidden = hideIfTooLong && ownIdeal < min;

    return (
        <span ref={box} className={cn('flex min-w-0 items-center overflow-hidden', className)}>
            <span ref={text}
                  className={cn('block leading-tight', twoLines ? 'whitespace-normal break-words' : 'truncate whitespace-nowrap')}
                  style={{fontSize: size, visibility: hidden ? 'hidden' : undefined}}>
                {children}
            </span>
        </span>
    );
}
