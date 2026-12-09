// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from "react";
import {useState} from "react";
import {Upload} from "lucide-react";
import {SamplerSlot} from "./SamplerSlot.tsx";
import {LibrarySample} from "./LibrarySample.tsx";
import {ConfirmDialog} from "@/components/ui/ConfirmDialog.tsx";
import {cn} from "@/lib/utils";
import type {SampleDetails} from "./SampleDetails.ts";

interface SamplerUIProps {
    slots: (SampleDetails | null)[];
    library: SampleDetails[];
    onUpload?: (files: File[]) => void;
    onPlaySlot?: (index: number) => void;
    onPlayLibrary?: (fileName: string) => void;
    onLoadToSlot?: (slotIndex: number, sample: SampleDetails) => void;
    onEjectSlot?: (index: number) => void;
    onToggleLoop?: (index: number) => void;
    loadedFilenames?: Set<string>;
    onDeleteSample?: (fileName: string) => void;
}

export function SamplerUI({
                              slots,
                              library,
                              onUpload,
                              onPlaySlot,
                              onPlayLibrary,
                              onLoadToSlot,
                              onEjectSlot,
                              onToggleLoop,
                              loadedFilenames,
                              onDeleteSample,
                          }: SamplerUIProps) {
    const [draggedSample, setDraggedSample] = useState<SampleDetails | null>(null);
    const [isDraggingFile, setIsDraggingFile] = useState(false);
    const [ejectSlotIndex, setEjectSlotIndex] = useState<number | null>(null);
    const [deleteFileName, setDeleteFileName] = useState<string | null>(null);
    const [longPressSample, setLongPressSample] = useState<SampleDetails | null>(null);
    const [hoveredSlotIndex, setHoveredSlotIndex] = useState<number | null>(null);

    // File upload handlers
    const handleFileSelect = (e: React.ChangeEvent<HTMLInputElement>) => {
        if (e.target.files && e.target.files.length > 0) {
            onUpload?.(Array.from(e.target.files));
            e.target.value = "";
        }
    };

    const handleFileDrop = (e: React.DragEvent) => {
        e.preventDefault();
        setIsDraggingFile(false);
        if (e.dataTransfer.files && e.dataTransfer.files.length > 0) {
            onUpload?.(Array.from(e.dataTransfer.files));
        }
    };

    // Sample drag & drop handlers
    const handleSampleDragStart = (sample: SampleDetails) => (e: React.DragEvent) => {
        setDraggedSample(sample);
        e.dataTransfer.effectAllowed = "copy";
    };

    const handleSlotDrop = (slotIndex: number) => (e: React.DragEvent) => {
        e.preventDefault();
        if (draggedSample) {
            onLoadToSlot?.(slotIndex, draggedSample);
            setDraggedSample(null);
        }
    };

    const confirmEject = () => {
        if (ejectSlotIndex !== null) {
            onEjectSlot?.(ejectSlotIndex);
            setEjectSlotIndex(null);
        }
    };

    // Touch tracking for long press
    const [touchPosition, setTouchPosition] = useState<{ x: number; y: number } | null>(null);
    const containerRef = React.useRef<HTMLDivElement>(null);
    const slotRefs = React.useRef<(HTMLDivElement | null)[]>([]);

    const handleTouchMoveGlobal = (e: React.TouchEvent) => {
        if (!longPressSample) return;

        const touch = e.touches[0];
        setTouchPosition({x: touch.clientX, y: touch.clientY});

        // Check which slot we're hovering over
        let foundSlot = false;
        slotRefs.current.forEach((slotEl, index) => {
            if (!slotEl) return;
            const rect = slotEl.getBoundingClientRect();
            if (
                touch.clientX >= rect.left &&
                touch.clientX <= rect.right &&
                touch.clientY >= rect.top &&
                touch.clientY <= rect.bottom
            ) {
                setHoveredSlotIndex(index);
                foundSlot = true;
            }
        });

        if (!foundSlot) {
            setHoveredSlotIndex(null);
        }
    };

    const handleTouchEndGlobal = () => {
        if (longPressSample && hoveredSlotIndex !== null) {
            onLoadToSlot?.(hoveredSlotIndex, longPressSample);
            if (navigator.vibrate) {
                navigator.vibrate(30);
            }
        }
        setLongPressSample(null);
        setTouchPosition(null);
        setHoveredSlotIndex(null);
    };

    return (
        <div
            ref={containerRef}
            className="h-full w-full flex flex-col relative"
            onTouchMove={handleTouchMoveGlobal}
            onTouchEnd={handleTouchEndGlobal}
        >
            {/* Slots Section */}
            <div className="p-4 md:p-6 pb-3 md:pb-4 border-b max-h-[50%] overflow-y-auto">
                <h3 className="text-sm font-semibold mb-3">Loaded Samples</h3>
                <div className="grid grid-cols-1 max-md:landscape:grid-cols-2 md:grid-cols-2 lg:grid-cols-4 gap-2">
                    {slots.map((slot, index) => (
                        <div
                            key={index}
                            ref={(el) => (slotRefs.current[index] = el)}
                            className={cn(
                                "transition-all",
                                hoveredSlotIndex === index && "ring-2 ring-primary rounded-lg"
                            )}
                        >
                            <SamplerSlot
                                slot={slot}
                                slotIndex={index}
                                onPlay={() => onPlaySlot?.(index)}
                                onToggleLoop={() => onToggleLoop?.(index)}
                                onEject={() => setEjectSlotIndex(index)}
                                onDrop={handleSlotDrop(index)}
                            />
                        </div>
                    ))}
                </div>
            </div>

            {/* Library Section - Scrollable */}
            <div className="flex-1 overflow-y-auto p-4 md:p-6">
                <h3 className="text-sm font-semibold mb-3">Sample Library</h3>
                <div className="grid grid-cols-1 max-md:landscape:grid-cols-2 md:grid-cols-2 lg:grid-cols-3 gap-2">
                    {/* Upload area */}
                    <label
                        className={cn(
                            "block rounded-lg border-2 border-dashed p-4 cursor-pointer transition-colors",
                            isDraggingFile
                                ? "border-primary bg-primary/5"
                                : "border-muted-foreground/25 hover:border-muted-foreground/50 bg-muted/20"
                        )}
                        onDragOver={(e) => {
                            e.preventDefault();
                            setIsDraggingFile(true);
                        }}
                        onDragLeave={() => setIsDraggingFile(false)}
                        onDrop={handleFileDrop}
                    >
                        <input
                            type="file"
                            accept="audio/*"
                            multiple
                            className="hidden"
                            onChange={handleFileSelect}
                        />
                        <div className="flex items-center gap-3 text-sm text-muted-foreground">
                            <Upload className="size-5 shrink-0"/>
                            <div>
                                <div className="font-medium">Upload samples</div>
                                <div className="text-xs">Click or drag & drop audio files</div>
                            </div>
                        </div>
                    </label>

                    {/* Library samples */}
                    {library.map((sample) => (
                        <LibrarySample
                            key={sample.fileName}
                            fileName={sample.fileName}
                            durationSeconds={sample.durationSeconds}
                            sizeKB={sample.sizeKB}
                            isPlaying={sample.isPlaying}
                            onPlay={() => onPlayLibrary?.(sample.fileName)}
                            onLoadToSlot={() => {
                                // Find first empty slot
                                const emptySlotIndex = slots.findIndex((s) => s === null);
                                if (emptySlotIndex !== -1) {
                                    onLoadToSlot?.(emptySlotIndex, sample);
                                }
                            }}
                            onDragStart={handleSampleDragStart(sample)}
                            onLongPressStart={() => setLongPressSample(sample)}
                            onLongPressEnd={handleTouchEndGlobal}
                            isLoaded={loadedFilenames?.has(sample.fileName) ?? false}
                            onDelete={() => setDeleteFileName(sample.fileName)}
                        />
                    ))}
                </div>
            </div>

            {/* Touch drag ghost */}
            {longPressSample && touchPosition && (
                <div
                    className="fixed pointer-events-none z-50"
                    style={{
                        left: touchPosition.x,
                        top: touchPosition.y,
                        transform: "translate(-50%, -50%)",
                    }}
                >
                    <div className="bg-card border-2 border-primary rounded-lg shadow-2xl p-3 scale-110 opacity-90">
                        <div className="text-sm font-medium truncate max-w-[200px]">
                            {longPressSample.fileName}
                        </div>
                        <div className="text-xs text-muted-foreground">
                            Drop on slot
                        </div>
                    </div>
                </div>
            )}

            {/* Eject Confirmation Dialog */}
            {ejectSlotIndex !== null && slots[ejectSlotIndex] && (
                <ConfirmDialog
                    open={ejectSlotIndex !== null}
                    onOpenChange={(o) => { if (!o) setEjectSlotIndex(null); }}
                    title="Eject sample?"
                    description={`Remove "${slots[ejectSlotIndex]?.fileName}" from slot ${ejectSlotIndex + 1}?`}
                    confirmText="Eject"
                    onConfirm={confirmEject}
                />
            )}

            {/* Delete Confirmation Dialog */}
            {deleteFileName !== null && (
                <ConfirmDialog
                    open={deleteFileName !== null}
                    onOpenChange={(o) => { if (!o) setDeleteFileName(null); }}
                    title="Delete sample?"
                    description={`Delete "${deleteFileName}" from the library? This cannot be undone.`}
                    confirmText="Delete"
                    onConfirm={() => { if (deleteFileName) onDeleteSample?.(deleteFileName); }}
                />
            )}
        </div>
    );
}
