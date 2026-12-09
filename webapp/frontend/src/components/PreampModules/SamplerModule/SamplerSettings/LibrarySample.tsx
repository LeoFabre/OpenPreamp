// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from "react";
import {Play, Music, GripVertical, Trash2} from "lucide-react";
import {cn} from "@/lib/utils";

interface LibrarySampleProps {
    fileName: string;
    durationSeconds: number;
    sizeKB: number;
    isPlaying?: boolean;
    onPlay?: () => void;
    onLoadToSlot?: () => void;
    draggable?: boolean;
    onDragStart?: (e: React.DragEvent) => void;
    onLongPressStart?: () => void;
    onLongPressEnd?: () => void;
    isLoaded?: boolean;
    onDelete?: () => void;
}

/** MM:SS.mm — minutes, seconds, centiseconds. */
function formatDuration(seconds: number): string {
    if (!isFinite(seconds) || seconds < 0) seconds = 0;
    const mins = Math.floor(seconds / 60);
    const secs = Math.floor(seconds % 60);
    const cs = Math.floor((seconds - Math.floor(seconds)) * 100);
    const p2 = (n: number) => n.toString().padStart(2, "0");
    return `${p2(mins)}:${p2(secs)}.${p2(cs)}`;
}

function formatSize(kb: number): string {
    if (kb < 1024) return `${kb}kb`;
    return `${(kb / 1024).toFixed(1)}mb`;
}

export function LibrarySample({
                                  fileName,
                                  durationSeconds,
                                  sizeKB,
                                  isPlaying,
                                  onPlay,
                                  onLoadToSlot,
                                  draggable = true,
                                  onDragStart,
                                  onLongPressStart,
                                  onLongPressEnd,
                                  isLoaded = false,
                                  onDelete,
                              }: LibrarySampleProps) {
    const cardRef = React.useRef<HTMLDivElement>(null);
    const [isLongPressing, setIsLongPressing] = React.useState(false);
    const longPressTimer = React.useRef<NodeJS.Timeout | null>(null);
    const hasMoved = React.useRef(false);

    const handleDragStart = (e: React.DragEvent) => {
        // Use the whole card as drag image
        if (cardRef.current) {
            e.dataTransfer.setDragImage(cardRef.current, 10, 10);
        }
        onDragStart?.(e);
    };

    // Long press handlers
    const handleTouchStart = () => {
        hasMoved.current = false;
        longPressTimer.current = setTimeout(() => {
            if (!hasMoved.current) {
                setIsLongPressing(true);
                onLongPressStart?.();
                // Haptic feedback if available
                if (navigator.vibrate) {
                    navigator.vibrate(50);
                }
            }
        }, 400); // 400ms for long press
    };

    const handleTouchEnd = () => {
        if (longPressTimer.current) {
            clearTimeout(longPressTimer.current);
        }
        if (isLongPressing) {
            onLongPressEnd?.();
        }
        setIsLongPressing(false);
        hasMoved.current = false;
    };

    const handleTouchMove = (e: React.TouchEvent) => {
        // Prevent scrolling when long pressing
        if (isLongPressing) {
            e.preventDefault();
        }

        // Allow small movements before canceling
        if (!hasMoved.current && longPressTimer.current) {
            hasMoved.current = true;
            clearTimeout(longPressTimer.current);
        }
    };

    return (
        <div
            ref={cardRef}
            className={cn(
                "group relative rounded-lg border border-border bg-card hover:bg-accent/50 transition-all select-none",
                isLongPressing && "scale-105 shadow-lg z-10"
            )}
            onTouchStart={handleTouchStart}
            onTouchEnd={handleTouchEnd}
            onTouchMove={handleTouchMove}
        >
            <div className="p-3 flex items-center gap-3">
                {/* Drag handle */}
                <div
                    className="cursor-grab active:cursor-grabbing text-muted-foreground/50 hover:text-muted-foreground transition-colors touch-none shrink-0"
                    draggable={draggable}
                    onDragStart={handleDragStart}
                    title="Drag to slot"
                >
                    <GripVertical className="size-4"/>
                </div>

                {/* Play button */}
                <button
                    onClick={(e) => {
                        e.stopPropagation();
                        onPlay?.();
                    }}
                    className={cn(
                        "size-10 shrink-0 rounded-md flex items-center justify-center transition-colors",
                        isPlaying
                            ? "bg-primary text-primary-foreground"
                            : "bg-muted hover:bg-muted-foreground/10"
                    )}
                >
                    {isPlaying ? (
                        <Music className="size-4"/>
                    ) : (
                        <Play className="size-4"/>
                    )}
                </button>

                {/* Sample info - clickable to load */}
                <div
                    className="flex-1 min-w-0 cursor-pointer"
                    onClick={onLoadToSlot}
                >
                    <div className="text-sm font-medium truncate">{fileName}</div>
                    <div className="text-xs text-muted-foreground font-mono">
                        {formatDuration(durationSeconds)} · {formatSize(sizeKB)}
                    </div>
                </div>

                {/* Delete button — disabled while the sample is loaded in a slot */}
                <button
                    onClick={(e) => {
                        e.stopPropagation();
                        if (!isLoaded) onDelete?.();
                    }}
                    disabled={isLoaded}
                    title={isLoaded ? "Eject it first to delete it" : "Delete from the library"}
                    className={cn(
                        "size-8 shrink-0 rounded-md flex items-center justify-center transition-colors",
                        isLoaded
                            ? "text-muted-foreground/30 cursor-not-allowed"
                            : "text-muted-foreground hover:bg-destructive/10 hover:text-destructive"
                    )}
                >
                    <Trash2 className="size-4"/>
                </button>
            </div>
        </div>
    );
}
