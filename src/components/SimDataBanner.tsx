import { es } from '../i18n/es';
import { Icon } from './icons';

/**
 * Impossible-to-miss banner: shown whenever the live source is the Simulator,
 * so dummy data is never mistaken for a real ESP32 reading (user requirement).
 * Gone the instant a real BLE/USB connection replaces it.
 */
export function SimDataBanner() {
  return (
    <div
      role="alert"
      className="flex items-center gap-4 rounded-2xl border-2 border-lvl-elevated-solid bg-lvl-elevated-bg px-5 py-5 text-lvl-elevated-fg sm:px-6"
    >
      <Icon name="bulb" size={28} />
      <div>
        <p className="text-2xl font-extrabold tracking-tight sm:text-3xl">{es.sim.bannerTitle}</p>
        <p className="mt-1 text-sm font-semibold sm:text-base">{es.sim.bannerBody}</p>
      </div>
    </div>
  );
}
