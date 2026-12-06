// Zigbee2MQTT external converter for the "Ode to Bruce" ornament (mWerks).
//
// Without it Z2M generates a definition with switches named after the
// endpoint numbers. With it the device has five switches:
//   state_play    (endpoint 10)  ON plays a clip; the ornament turns it OFF when done
//   state_upload  (endpoint 11)  ON restarts it into Wi-Fi upload mode (clips, firmware)
//   state_led     (endpoint 12)  RGB colour cycle during playback on/off (saved)
//   state_mute    (endpoint 13)  ON mutes the audio (saved)
//   state_countdown (endpoint 17)  Christmas countdown on the idle screen on/off (saved)
//
// Install: copy to <z2m data>/external_converters/, restart Zigbee2MQTT, and
// re-interview the ornament (Device > Interview) so it picks up new endpoints.
import * as m from 'zigbee-herdsman-converters/lib/modernExtend';

export default {
    zigbeeModel: ['Ode to Bruce'],
    model: 'Ode to Bruce',
    vendor: 'mWerks',
    description: 'Christmas ornament that plays a video clip when switched on',
    extend: [
        m.deviceEndpoints({endpoints: {play: 10, upload: 11, led: 12, mute: 13, countdown: 17}}),
        m.onOff({endpointNames: ['play', 'upload', 'led', 'mute', 'countdown'], powerOnBehavior: false}),
    ],
};
