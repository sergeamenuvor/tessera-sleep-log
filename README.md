# Sleep log

A plugin for [Tessera](https://github.com/MaxGramser/homeassistant_espscreen) touch screens that shows when your child
fell asleep and woke up, logged with any button in Home Assistant. The tile says asleep or awake, since when and for how
long. With more room it also shows how long last night was, today's naps, the sleep of the last 24 hours with a bar of
those hours (now is at the right), and the last sleeps. A sleep that began between 6:00 and 18:00 counts as a nap, any
other as the night's.

A tap opens the last 7 days as bars over the whole screen, each row from midnight to midnight, with the times in the bars
and the hours slept that day. A night is cut at midnight: its evening bar has the time it began, its morning bar the time
it ended. A nap too short for its times is drawn a little wider, and bars may move aside where a day is full; the times
and the hours are exact. In English and German.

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
