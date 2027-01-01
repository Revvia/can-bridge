// Runs the script of examples/web-bluetooth.html with an imitated page and browser.
// Commands go out as lines with "C" and the bytes. What comes in are lines with "A", "S"
// or "F" and the bytes, as over USB. test_site.py connects this to the real firmware.

import { readFileSync } from 'node:fs';
import { createInterface } from 'node:readline';

const source = readFileSync(new URL('../examples/web-bluetooth.html', import.meta.url), 'utf8');
const script = /<script type="module">(.*)<\/script>/s.exec(source)[1];
const elements = {};
const letters = { a7cbf861: 'S', '2ec34966': 'F', cfb37bcc: 'A' };
const characteristics = {};
const written = [];
const until = async (isTrue) => {
    while (!isTrue()) {
        await new Promise((resolve) => setTimeout(resolve, 10));
    }
};

class Element extends EventTarget {
    textContent = '';
    disabled = false;
    press() {
        if (this.disabled) {
            throw new Error('This button is off');
        }

        this.dispatchEvent(new Event('click'));
    }
}

for (const [, id, isOff] of source.matchAll(/ id="(\w+)"[^>]*?( disabled)?>/g)) {
    elements[id] = new Element();
    elements[id].disabled = Boolean(isOff);
}

elements.bitrate.value = '250';

class Characteristic extends EventTarget {
    reads = 0;
    // As in Chrome on Linux, where the first start outlives disconnect() and a second does nothing
    async startNotifications() {
        this.notifies ||= !this.isStarted;
        this.isStarted = true;
    }
    async stopNotifications() {
        this.notifies = this.isStarted = false;
    }
    async readValue() {
        // Empty until pairing is done
        return new DataView(new ArrayBuffer(this.reads++ < 1 ? 0 : 44));
    }
    async writeValueWithResponse(bytes) {
        written.push(Buffer.from(bytes).toString('hex'));
        console.log(`C ${Buffer.from(bytes).toString('hex')}`);
    }
}

const device = new EventTarget();
device.gatt = {
    async connect() {
        this.connected = true;

        return this;
    },
    disconnect() {
        this.connected = false;
        Object.values(characteristics).forEach((one) => (one.notifies = false));
        device.dispatchEvent(new Event('gattserverdisconnected'));
    },
    async getPrimaryService() {
        return { getCharacteristic: async (uuid) => (characteristics[letters[uuid.slice(0, 8)]] ??= new Characteristic()) };
    },
};

globalThis.document = { getElementById: (id) => elements[id] };
Object.defineProperty(globalThis, 'navigator', { value: { bluetooth: { requestDevice: async () => device } } });
createInterface({ input: process.stdin }).on('line', (line) => {
    const [letter, bytes] = line.split(' ');
    const characteristic = characteristics[letter];

    if (characteristic?.notifies) {
        characteristic.value = new DataView(Uint8Array.from(Buffer.from(bytes, 'hex')).buffer);
        characteristic.dispatchEvent(new Event('characteristicvaluechanged'));
    }
});

await import(`data:text/javascript,${encodeURIComponent(script)}`);

let bothOff = true;
const send = async (frame) => {
    elements.frame.value = frame;
    elements.send.press();
    bothOff &&= elements.send.disabled && elements.disconnect.disabled;
    await until(() => !elements.send.disabled);
};

elements.connect.press();
await until(() => !elements.send.disabled);
await until(() => elements.status.textContent.startsWith('Only listens, 250 kbit/s'));
await send('123#AABB');
await until(() => elements.log.textContent.includes('456#AA'));
await send('1ABCDEF0#');
await until(() => elements.log.textContent.includes('1ABCDEF0#'));
await send('800#00');
const refused = elements.error.textContent;
await send('nonsense');
const nonsense = elements.error.textContent;
elements.disconnect.press();
bothOff &&= elements.send.disabled && elements.disconnect.disabled;
await until(() => !elements.connect.disabled);
const last = written.slice(-2);
const status = elements.status.textContent;
elements.connect.press();
await until(() => !elements.send.disabled);
await until(() => elements.status.textContent.startsWith('Only listens, 250 kbit/s'));
const again = elements.error.textContent;

// The connection ends while a command waits for its answer.
elements.disconnect.press();
device.gatt.disconnect();
await new Promise((resolve) => setTimeout(resolve, 200));
const lost = elements.error.textContent;
const log = elements.log.textContent.split('\n').map((line) => line.replace(/^\S+\s+/, ''));
console.log(`R ${JSON.stringify({
    log: log.filter((line) => !/^10[0-9A-F]#00$/.test(line)),
    errors: [refused, nonsense],
    status,
    last,
    again,
    lost,
    bothOff,
})}`);
process.exit();
