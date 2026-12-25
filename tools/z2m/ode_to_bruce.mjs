// Zigbee2MQTT external converter for the "Ode to Bruce" ornament (Nakatomi).
//
// Without it Z2M generates a definition with switches named after the
// endpoint numbers. With it the device has:
//   state_play     (endpoint 10)  ON plays a clip; the ornament turns it OFF when done
//   state_upload   (endpoint 11)  ON restarts it into Wi-Fi upload mode (clips, firmware)
//   state_led      (endpoint 12)  RGB colour cycle during playback on/off (saved)
//   state_mute     (endpoint 13)  ON mutes the audio (saved)
//   volume         (endpoint 14)  0-100 % (saved)
//   clip           (endpoint 15)  set N to play clip N (# on the upload page), 0 stops; shows the playing clip, 0 when idle
//   state_shuffle  (endpoint 16)  ON = random order, OFF = in order (saved)
//   state_countdown (endpoint 17)  Christmas countdown on the idle screen on/off (saved)
//   countdown_from  (endpoint 18)  hour (0-23) the countdown comes on (saved, default 7)
//   countdown_until (endpoint 19)  hour (0-24) it goes off (saved, default 23); from > until runs
//                                  past midnight, from = until shows it all day
//   state_rotate    (endpoint 20)  ON = picture upside down (180°), for an ornament hung the other way round (saved)
//   state_second_day (endpoint 21)  ON = Christmas animation on 26 December too, not only on the 25th (saved)
//
// Install: copy to <z2m data>/external_converters/, restart Zigbee2MQTT, and
// re-interview the ornament (Device > Interview) so it picks up new endpoints.
import * as m from 'zigbee-herdsman-converters/lib/modernExtend';
import * as exposes from 'zigbee-herdsman-converters/lib/exposes';

const e = exposes.presets;
const ea = exposes.access;

// Volume, clip number and countdown hours: the Analog Output present value on endpoints 14, 15, 18 and 19.
const NUMBERS = {volume: 14, clip: 15, countdown_from: 18, countdown_until: 19};

function analogNumbers() {
    return {
        isModernExtend: true,
        exposes: [
            e.numeric('volume', ea.ALL).withValueMin(0).withValueMax(100).withUnit('%')
                .withDescription('Audio volume (saved on the ornament)'),
            // No max: the clip count varies, and without one the frontend shows a
            // number field instead of a slider (dragging would start clips).
            e.numeric('clip', ea.ALL).withValueMin(0).withLabel('Play clip number')
                .withDescription('Write N to play clip N (numbered as on the upload page), 0 stops. ' +
                    'Shows the clip that is playing, 0 when idle'),
            e.numeric('countdown_from', ea.ALL).withValueMin(0).withValueMax(23).withUnit('h')
                .withLabel('Countdown from')
                .withDescription('Hour the Christmas countdown comes on (local time, saved on the ornament)'),
            e.numeric('countdown_until', ea.ALL).withValueMin(0).withValueMax(24).withUnit('h')
                .withLabel('Countdown until')
                .withDescription('Hour the countdown goes off; earlier than "from" runs past midnight, ' +
                    'equal to "from" shows it all day'),
        ],
        fromZigbee: [{
            cluster: 'genAnalogOutput',
            type: ['attributeReport', 'readResponse'],
            convert: (model, msg) => {
                if (msg.data.presentValue === undefined) return;
                const key = Object.keys(NUMBERS).find((k) => NUMBERS[k] === msg.endpoint.ID);
                if (key) return {[key]: Math.round(msg.data.presentValue)};
            },
        }],
        toZigbee: [{
            key: Object.keys(NUMBERS),
            convertSet: async (entity, key, value, meta) => {
                const endpoint = meta.device.getEndpoint(NUMBERS[key]);
                await endpoint.write('genAnalogOutput', {presentValue: Number(value)});
                return {state: {[key]: Number(value)}};
            },
            convertGet: async (entity, key, meta) => {
                await meta.device.getEndpoint(NUMBERS[key]).read('genAnalogOutput', ['presentValue']);
            },
        }],
        configure: [async (device, coordinatorEndpoint) => {
            for (const id of Object.values(NUMBERS)) {
                const endpoint = device.getEndpoint(id);
                await endpoint.bind('genAnalogOutput', coordinatorEndpoint);
                await endpoint.configureReporting('genAnalogOutput', [{
                    attribute: 'presentValue', minimumReportInterval: 0,
                    maximumReportInterval: 3600, reportableChange: 1,
                }]);
            }
        }],
    };
}

export default {
    zigbeeModel: ['Ode to Bruce'],
    model: 'Ode to Bruce',
    vendor: 'Nakatomi',
    description: 'Christmas ornament that plays a video clip when switched on',
    extend: [
        m.deviceEndpoints({endpoints: {play: 10, upload: 11, led: 12, mute: 13, volume: 14, clip: 15, shuffle: 16,
            countdown: 17, countdown_from: 18, countdown_until: 19, rotate: 20, second_day: 21}}),
        m.onOff({endpointNames: ['play', 'upload', 'led', 'mute', 'shuffle', 'countdown', 'rotate', 'second_day'],
            powerOnBehavior: false}),
        analogNumbers(),
    ],
};
