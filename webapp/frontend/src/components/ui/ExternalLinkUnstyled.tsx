// SPDX-License-Identifier: PolyForm-Shield-1.0.0

type ExternalLinkUnstyledProps = {
  readonly className: string;
  readonly href: string;
  readonly children: React.ReactNode;
};

export function ExternalLinkUnstyled({
  className,
  href,
  children,
}: ExternalLinkUnstyledProps) {
  return (
    <a className={className} href={href} target='_blank' rel='noreferrer'>
      {children}
    </a>
  );
}
