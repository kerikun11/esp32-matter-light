"""Exercise production history/automation code with host mutex and LED stubs."""
from pathlib import Path
import subprocess
import tempfile
import unittest

MAIN = Path(__file__).resolve().parents[1] / 'main'


class HistoryTests(unittest.TestCase):
    def test_ring_cursor_concurrency_and_off_observation(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for folder in ['system', 'drivers']:
                (root / 'device_common' / folder).mkdir(parents=True)
            (root / 'device_common/system/lockable.h').write_text('''#pragma once
#include <mutex>
using Mutex = std::recursive_mutex;
using Lock = std::lock_guard<Mutex>;
''')
            (root / 'device_common/system/app_log.h').write_text('#define LOGW(...) ((void)0)\n')
            (root / 'device_common/drivers/rgb_led.h').write_text('''#pragma once
struct RgbLed { enum class Color { kMagenta,kRed,kOff,kCyan,kYellow,kBlue,kWhite }; };
''')
            (root / 'test.cpp').write_text(r'''
#include <cassert>
#include <thread>
#include "app/light_history.h"
#include "app/smart_light_automation.h"
int main() {
  LightHistory h;
  h.begin(123);
  HistoryEvent events[32];
  assert(h.read(0,0,events,32).count == 0);
  auto op=h.nextOperation();
  for(int i=0;i<600;++i) {
    HistoryEvent e; e.time_ms=i; e.operation_id=op; e.snapshot.brightness=i%101;
    h.append(e);
  }
  auto page=h.read(0,0,events,32);
  assert(page.boot_id==123 && page.oldest==89 && page.latest==600 && page.overwritten==88);
  assert(page.count==32 && events[0].sequence==89 && events[31].sequence==120);
  assert(events[0].operation_id==op && events[0].snapshot.brightness==88);
  assert(h.read(120,125,events,32).count==5 && events[4].sequence==125);
  assert(h.read(UINT32_MAX,0,events,32).count==0);
  std::thread writer([&]{for(int i=0;i<1000;++i) h.append({});});
  for(int i=0;i<100;++i) { auto p=h.read(0,0,events,32); for(size_t j=1;j<p.count;++j) assert(events[j].sequence==events[j-1].sequence+1); }
  writer.join();
  PendingObservation observation;
  observation.active=true; observation.sent_ms=10000;
  assert(!observation.due(14999) && observation.due(15000) && observation.due(16000));
  observation.active=false; assert(!observation.due(16000));
  observation={ {LightRequest::Target::kLight,LightRequest::Action::kOff,op,RequestSource::kMatter},20000,true};
  assert(!observation.due(24999) && observation.due(25000));
  for(int occupied=0;occupied<2;++occupied) for(int linked=0;linked<2;++linked) {
    SmartLightRuntimeState s; s.light_state=true; s.switch_state=linked; s.occupancy_state=occupied;
    s.seconds_since_last_motion=occupied?0:600; s.light_off_timeout_seconds=300;
    auto before=s; auto request=observation.request;
    SmartLightAutomation::applyRequest(request,s);
    assert(!s.light_state && SmartLightAutomation::selectOutput(before,s,&request)==LightOutput::kOff);
    SmartLightAutomation::applyOccupancyRules(s); assert(!s.light_state);
  }
}
''')
            executable = root / 'test'
            subprocess.run(['g++', '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                            '-I'+str(root), '-I'+str(MAIN), str(root/'test.cpp'),
                            str(MAIN/'app/light_history.cpp'), str(MAIN/'app/smart_light_automation.cpp'),
                            '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True)
