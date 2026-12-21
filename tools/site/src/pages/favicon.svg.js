import badge from '../../../../design/brand/lux-badge.svg?raw';

export function GET() {
  return new Response(badge, { headers: { 'Content-Type': 'image/svg+xml' } });
}
