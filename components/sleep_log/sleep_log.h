#pragma once
#include "esphome/core/component.h"
#include "esphome/components/smart_display/plugin_api.h"

namespace esphome::sleep_log {

// The plugin: the tile "log" and the card "week", both drawn from a sensor with the lists "starts" and "ends".
class SleepLog : public Component, public tessera::Plugin {
 public:
  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
};

}  // namespace esphome::sleep_log
