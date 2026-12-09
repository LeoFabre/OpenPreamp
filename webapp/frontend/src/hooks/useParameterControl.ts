// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import { useEffect, useRef, useState } from 'react';
import { setParam } from '../lib/sushi.ts';

interface UseParameterControlOptions {
  trackName: string;
  processorName: string;
  parameterName: string;
  valueDefault: number;
  sendUpdates: boolean;
  logChange?: boolean;
  externalValue?: number;
  throttleRate?: number; // nombre d'envois par seconde (défaut: 20)
  /** Durée du lerp d'affichage quand une update externe arrive (ms). 0 = snap. */
  externalLerpMs?: number;
}

// ease-out cubic — démarre vite, finit en douceur
const easeOutCubic = (t: number): number => 1 - Math.pow(1 - t, 3);

export function useParameterControl({
                                      trackName,
                                      processorName,
                                      parameterName,
                                      valueDefault,
                                      sendUpdates,
                                      externalValue,
                                      throttleRate = 33, // Number of updates per second
                                      externalLerpMs = 120,
                                    }: UseParameterControlOptions) {
    const [valueRaw, setValueRaw] = useState(valueDefault);
    const isEditingRef = useRef(false);
    const throttleTimeoutRef = useRef<number | null>(null);
    const lastSentValueRef = useRef<number | null>(null);
    const pendingValueRef = useRef<number | null>(null);

    // --- Lerp d'affichage des updates externes (sushi / autre client) ---
    const animFrameRef = useRef<number | null>(null);
    const hasSyncedRef = useRef(false);   // 1er sync = snap, pas de balayage au chargement
    // Valeur affichée courante, lue par l'anim sans la mettre en dépendance d'effet
    const valueRawRef = useRef(valueRaw);
    valueRawRef.current = valueRaw;

    const cancelAnim = () => {
        if (animFrameRef.current !== null) {
            cancelAnimationFrame(animFrameRef.current);
            animFrameRef.current = null;
        }
    };

    const throttleDelayMs = 1000 / throttleRate;

    // Sync depuis l'extérieur, seulement si l'utilisateur n'édite pas.
    // Au lieu de snapper, on lerp l'affichage de la position courante vers la cible.
    useEffect(() => {
        if (isEditingRef.current || typeof externalValue !== 'number') {
            return;
        }

        const target = externalValue;
        const start = valueRawRef.current;
        cancelAnim();

        // Premier sync, lerp désactivé, ou delta négligeable → snap direct
        if (!hasSyncedRef.current || externalLerpMs <= 0 || Math.abs(target - start) < 1e-4) {
            hasSyncedRef.current = true;
            setValueRaw(target);
            return;
        }

        const delta = target - start;
        let startTime: number | null = null;

        const tick = (now: number) => {
            if (isEditingRef.current) {           // l'utilisateur a pris la main
                animFrameRef.current = null;
                return;
            }
            if (startTime === null) startTime = now;
            const t = Math.min((now - startTime) / externalLerpMs, 1);
            setValueRaw(start + delta * easeOutCubic(t));
            if (t < 1) {
                animFrameRef.current = requestAnimationFrame(tick);
            } else {
                animFrameRef.current = null;
            }
        };
        animFrameRef.current = requestAnimationFrame(tick);

        return cancelAnim;
    }, [externalValue, externalLerpMs]);

    // Clean timeouts + anim
    useEffect(() => {
        return () => {
            if (throttleTimeoutRef.current !== null) {
                clearTimeout(throttleTimeoutRef.current);
            }
            cancelAnim();
        };
    }, []);

    const setValueRawWithSend = (newVal: number) => {
        setValueRaw(newVal);

        if (!sendUpdates) return;

        if (throttleTimeoutRef.current === null) {
            setParam(trackName, processorName, parameterName, newVal);
            lastSentValueRef.current = newVal;

            throttleTimeoutRef.current = window.setTimeout(() => {
                throttleTimeoutRef.current = null;

                if (pendingValueRef.current !== null &&
                    pendingValueRef.current !== lastSentValueRef.current) {
                    setParam(trackName, processorName, parameterName, pendingValueRef.current);
                    lastSentValueRef.current = pendingValueRef.current;
                }
                pendingValueRef.current = null;
            }, throttleDelayMs);
        } else {
            pendingValueRef.current = newVal;
        }
    };

    const onPointerDown = () => {
        isEditingRef.current = true;
        cancelAnim();   // l'utilisateur reprend la main → stop le lerp externe
    };

    const onPointerUp = () => {
        // on release, immediately send any pending value
        if (pendingValueRef.current !== null && pendingValueRef.current !== lastSentValueRef.current) {
            setParam(trackName, processorName, parameterName, pendingValueRef.current);
            lastSentValueRef.current = pendingValueRef.current;
            pendingValueRef.current = null;
        }

        // Clear throttle
        if (throttleTimeoutRef.current !== null) {
            clearTimeout(throttleTimeoutRef.current);
            throttleTimeoutRef.current = null;
        }

        // reenable external updates after a short delay
        setTimeout(() => {
            isEditingRef.current = false;
        }, 150);
    };

    return {
        valueRaw,
        setValueRaw: setValueRawWithSend,
        onPointerDown,
        onPointerUp,
    };
}
