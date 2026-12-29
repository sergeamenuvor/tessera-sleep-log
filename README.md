# Sleep log

A plugin for [Tessera](https://github.com/MaxGramser/homeassistant_espscreen) touch screens that shows when your child
fell asleep and woke up, logged with any button in Home Assistant. The tile says asleep or awake, since when and for
how long; a larger tile also lists the last stretches, purple for asleep and yellow for awake. A tap opens every
stretch of a day with its times and length, newest first; the arrows go to other days. A stretch stands on the day it
began, so a night stands on the evening before. The key **7 days** shows the week as bars, each row from noon to noon,
with the hours slept. In English and German.

## Set up

1. Copy [`home-assistant/sleep_log.yaml`](home-assistant/sleep_log.yaml) to `/config/packages/sleep_log.yaml`. If you
   do not use packages yet, add this to `configuration.yaml`:

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

   Restart Home Assistant. You now have `sensor.sleep_log` and the scripts a button runs.
2. Make an automation: your button's press runs **Sleep log: asleep or awake**, its long press **Sleep log: undo last
   press**.
3. In Tessera, open **Plugins**, choose **Add with a link** and paste the address of this repository. Add the plugin to
   a screen, put the tile **Sleep log** on a page and choose `sensor.sleep_log`.

## Good to know

- Pressed too late? Run the script by hand and fill in **Minutes ago**.
- Home Assistant keeps the log, the last 60 sleeps; the screen only shows it.
- Tested on Tessera's preview bench, not yet on a real screen.
