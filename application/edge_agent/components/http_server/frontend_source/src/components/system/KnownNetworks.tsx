import { createSignal, For, onMount, Show, type Component } from 'solid-js';
import { t } from '../../i18n';
import { addWifiNetwork, fetchWifiNetworks, removeWifiNetwork } from '../../api/client';
import { pushToast } from '../../state/toast';
import { Button } from '../ui/Button';
import { TextInput } from '../ui/FormField';

const MIN_PASSWORD_LENGTH = 8;

/** Extra Wi-Fi networks the device falls back to; changes apply immediately, no restart needed. */
export const KnownNetworks: Component = () => {
  const [networks, setNetworks] = createSignal<string[]>([]);
  const [ssid, setSsid] = createSignal('');
  const [password, setPassword] = createSignal('');
  const [busy, setBusy] = createSignal(false);

  const run = async (action: () => Promise<{ networks: { ssid: string }[] }>) => {
    setBusy(true);
    try {
      const data = await action();
      setNetworks(data.networks.map((item) => item.ssid));
      return true;
    } catch (error) {
      pushToast(error instanceof Error ? error.message : String(error), 'error');
      return false;
    } finally {
      setBusy(false);
    }
  };

  const add = async () => {
    const name = ssid().trim();
    if (!name) {
      pushToast(t('wifiValidationSsidRequired') as string, 'error');
      return;
    }
    if (password().length > 0 && password().length < MIN_PASSWORD_LENGTH) {
      pushToast(t('wifiValidationPasswordLength') as string, 'error');
      return;
    }
    if (await run(() => addWifiNetwork(name, password()))) {
      setSsid('');
      setPassword('');
      pushToast(t('knownNetworksAdded') as string);
    }
  };

  onMount(() => {
    void run(fetchWifiNetworks);
  });

  return (
    <div class="pt-2">
      <p class="mb-3 text-sm text-[var(--color-text-muted)]">{t('knownNetworksHint') as string}</p>
      <Show
        when={networks().length > 0}
        fallback={<p class="mb-3 text-sm">{t('knownNetworksEmpty') as string}</p>}
      >
        <ul class="mb-3 space-y-1">
          <For each={networks()}>
            {(name) => (
              <li class="flex items-center justify-between gap-3 text-sm">
                <span class="truncate">{name}</span>
                <Button
                  variant="danger-ghost"
                  size="xs"
                  type="button"
                  disabled={busy()}
                  onClick={() => void run(() => removeWifiNetwork(name))}
                >
                  {t('knownNetworksRemove') as string}
                </Button>
              </li>
            )}
          </For>
        </ul>
      </Show>
      <div class="grid gap-3 sm:grid-cols-2">
        <TextInput
          label={t('wifiSsid')}
          autocomplete="off"
          value={ssid()}
          onInput={(event) => setSsid(event.currentTarget.value)}
        />
        <TextInput
          type="password"
          label={t('wifiPassword')}
          autocomplete="new-password"
          value={password()}
          onInput={(event) => setPassword(event.currentTarget.value)}
        />
      </div>
      <div class="mt-3">
        <Button type="button" disabled={busy()} onClick={() => void add()}>
          {t('knownNetworksAdd') as string}
        </Button>
      </div>
    </div>
  );
};
