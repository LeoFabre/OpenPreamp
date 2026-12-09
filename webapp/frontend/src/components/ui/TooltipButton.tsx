// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import { Tooltip, TooltipContent, TooltipTrigger } from '@/components/ui/tooltip.tsx';
import { Button, buttonVariants } from '@/components/ui/button.tsx';
import type { VariantProps } from 'class-variance-authority';

interface TooltipButtonProps extends React.ComponentProps<'button'>, VariantProps<typeof buttonVariants> {
  tooltip?: string;
  icon?: React.ReactNode;
  children?: React.ReactNode;
  asChild?: boolean;
}

export function TooltipButton({
  tooltip,
  icon,
  children,
  ...buttonProps
}: TooltipButtonProps) {
  if (!tooltip) {
    return <Button {...buttonProps}>{icon || children}</Button>;
  }

  return (
    <Tooltip>
      <TooltipTrigger asChild>
        <Button {...buttonProps}>
          {icon || children}
        </Button>
      </TooltipTrigger>
      <TooltipContent>
        <p>{tooltip}</p>
      </TooltipContent>
    </Tooltip>
  );
}
