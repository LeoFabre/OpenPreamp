// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {AlertTriangle, Music, Play, Repeat} from "lucide-react";
import {cn} from "@/lib/utils";
import {EjectIcon} from "@/components/ui/icons/EjectIcon.tsx";
import type {SampleDetails} from "./SampleDetails.ts";

interface SamplerSlotProps {
    slot: SampleDetails | null;
    slotIndex: number;
    onPlay?: () => void;
    onToggleLoop?: () => void;
    onEject?: () => void;
    onDrop?: (e: React.DragEvent) => void;
}

export function SamplerSlot({
                                slot,
                                slotIndex,
                                onPlay,
                                onToggleLoop,
                                onEject,
                                onDrop,
                            }: SamplerSlotProps) {
    if (!slot) {
        return (
            <div
                className="relative h-16 rounded-lg border-2 border-dashed border-muted-foreground/25 bg-muted/20 p-3 flex items-center justify-center text-xs text-muted-foreground hover:border-muted-foreground/50 hover:bg-muted/30 transition-colors"
                onDragOver={(e) => e.preventDefault()}
                onDrop={onDrop}
            >
                <span className="font-mono">Slot {slotIndex + 1}</span>
            </div>
        );
    }

    // Engine could not decode the configured file: the slot is silent (the pad
    // plays nothing). Flag it red with the reason instead of looking loaded.
    const hasError = !!slot.error;

    return (
        <div
            className={cn(
                "relative h-16 rounded-lg border p-2 flex items-center gap-2",
                hasError ? "border-destructive/60 bg-destructive/5" : "border-border bg-card"
            )}
            onDragOver={(e) => e.preventDefault()}
            onDrop={onDrop}
            title={hasError ? slot.errorReason : undefined}
        >
            {/* Play button (or error glyph) */}
            <button
                onClick={onPlay}
                className={cn(
                    "size-10 shrink-0 rounded-md flex items-center justify-center transition-colors",
                    hasError
                        ? "bg-destructive/10 text-destructive cursor-help"
                        : slot.isPlaying
                            ? "bg-primary text-primary-foreground"
                            : "bg-primary/10 hover:bg-primary/20 active:bg-primary/30"
                )}
            >
                {hasError ? (
                    <AlertTriangle className="size-4"/>
                ) : slot.isPlaying ? (
                    <Music className="size-4"/>
                ) : (
                    <Play className="size-4 fill-primary text-primary"/>
                )}
            </button>

            {/* Sample info */}
            <div className="flex-1 min-w-0">
                <div className="text-xs font-medium truncate">{slot.fileName}</div>
                {hasError ? (
                    <div className="text-[10px] text-destructive truncate">
                        {slot.errorReason ?? "failed to load"}
                    </div>
                ) : (
                    <div className="text-[10px] text-muted-foreground font-mono">
                        Slot {slotIndex + 1}
                    </div>
                )}
            </div>

            {/* Actions */}
            <div className="flex items-center gap-1 shrink-0">
                <button
                    onClick={onToggleLoop}
                    className={cn(
                        "size-7 rounded flex items-center justify-center transition-colors",
                        slot.isLooping
                            ? "bg-primary/20 text-primary"
                            : "text-muted-foreground hover:bg-muted"
                    )}
                >
                    <Repeat className="size-3.5"/>
                </button>
                <button
                    onClick={onEject}
                    className="size-7 rounded flex items-center justify-center text-muted-foreground hover:bg-destructive/10 hover:text-destructive transition-colors"
                >
                    <EjectIcon/>
                </button>
            </div>
        </div>
    );
}
