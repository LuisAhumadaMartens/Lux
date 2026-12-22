import favicon from '../../../../design/brand/lux-mark-light-outline.svg?raw';

export function GET() {
  return new Response(favicon, { headers: { 'Content-Type': 'image/svg+xml' } });
}
