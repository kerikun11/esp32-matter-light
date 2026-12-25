"""Check production RMT conversion preserves raw IR levels and durations."""
from pathlib import Path
import subprocess
import tempfile
import unittest

MAIN = Path(__file__).resolve().parents[1] / 'main'


class IrWaveformTests(unittest.TestCase):
    def test_raw_intervals_and_rmt_boundaries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'driver').mkdir()
            (root / 'driver/rmt_types.h').write_text('''#pragma once
#include <cstdint>
union rmt_symbol_word_t {
 struct { uint32_t duration0:15, level0:1, duration1:15, level1:1; };
 uint32_t val;
};
''')
            (root / 'test.cpp').write_text(r'''
#include <cstddef>
#include <cassert>
#include <utility>
#include "drivers/ir_waveform.h"
using Interval = std::pair<unsigned, unsigned>;
void check(const std::vector<uint16_t>& input) {
 const auto symbols = makeIrWaveform(input);
 std::vector<Interval> actual, expected;
 auto append = [](auto& out, unsigned level, unsigned duration) {
   if (!duration) return;
   if (!out.empty() && out.back().first == level) out.back().second += duration;
   else out.emplace_back(level, duration);
 };
 bool ended = false;
 for (auto s : symbols) {
   for (auto half : {Interval{unsigned(s.level0),unsigned(s.duration0)}, Interval{unsigned(s.level1),unsigned(s.duration1)}}) {
     if (!half.second) { ended = true; continue; }
     assert(!ended);
     append(actual, half.first, half.second);
   }
 }
 for (size_t i=0;i<input.size();++i) append(expected, !(i&1), input[i]);
 assert(actual==expected);
}
int main() {
 for (auto v : {std::vector<uint16_t>{}, {0}, {500}, {500,500},
                {9000,4500,560}, {32767,32768,65535}, {0,20,0,30,40}}) check(v);
 for (unsigned n=1;n<=800;++n) {
   std::vector<uint16_t> raw(n);
   for(unsigned i=0;i<n;++i) raw[i]=(i*7919+n*37)%65536;
   check(raw);
 }
 auto typical=makeIrWaveform(std::vector<uint16_t>(83,560));
 assert(typical.size()==42 && typical.back().duration1==0);
}
''')
            executable = root / 'test'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-I'+str(root), '-I'+str(MAIN), str(root/'test.cpp'), str(MAIN/'drivers/ir_waveform.cpp'),
                            '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True)
