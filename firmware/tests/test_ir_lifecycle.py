"""Run production IR driver, capture, learning and storage with fake hardware."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

MAIN = Path(__file__).resolve().parents[1] / 'main'


class IrLifecycleTests(unittest.TestCase):
    def test_capture_learning_storage_and_transmit_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            headers = {
                'esp_attr.h': '#pragma once\n#define IRAM_ATTR\n',
                'esp_err.h': '''#pragma once
#include <cassert>
using esp_err_t=int;
constexpr int ESP_OK=0, ESP_FAIL=-1, ESP_ERR_INVALID_ARG=258, ESP_ERR_INVALID_STATE=259;
#define ESP_ERROR_CHECK(x) assert((x)==ESP_OK)
''',
                'esp_timer.h': '#pragma once\n#include <cstdint>\nextern int64_t clock_us;\ninline int64_t esp_timer_get_time(){return clock_us;}\n',
                'esp_intr_alloc.h': '#pragma once\n#define ESP_INTR_FLAG_IRAM 1\n',
                'freertos/FreeRTOS.h': '''#pragma once
#include <cassert>
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
extern int critical_depth;
#define portENTER_CRITICAL(m) (++critical_depth)
#define portEXIT_CRITICAL(m) (--critical_depth)
#define portENTER_CRITICAL_ISR(m) (++critical_depth)
#define portEXIT_CRITICAL_ISR(m) (--critical_depth)
''',
                'driver/gpio.h': '''#pragma once
#include <cstdint>
#include "esp_err.h"
using gpio_num_t=int;
constexpr int GPIO_NUM_NC=-1, GPIO_MODE_INPUT=1, GPIO_INTR_ANYEDGE=3;
struct gpio_config_t {uint64_t pin_bit_mask;int mode;int intr_type;};
extern bool rx_enabled;
extern void (*rx_handler)(void*);
extern void* rx_arg;
inline int gpio_config(const gpio_config_t*){return ESP_OK;}
inline int gpio_install_isr_service(int){return ESP_ERR_INVALID_STATE;}
inline int gpio_isr_handler_add(int,void(*fn)(void*),void* arg){rx_handler=fn;rx_arg=arg;rx_enabled=true;return ESP_OK;}
inline int gpio_intr_disable(int){rx_enabled=false;return ESP_OK;}
inline int gpio_intr_enable(int){rx_enabled=true;return ESP_OK;}
''',
                'soc/soc_caps.h': '#pragma once\n#define SOC_RMT_MEM_WORDS_PER_CHANNEL 48\n',
                'soc/gpio_struct.h': '#pragma once\ninline int GPIO;\n',
                'hal/gpio_ll.h': '#pragma once\nextern bool rx_high;\ninline int gpio_ll_get_level(int*,int){return rx_high;}\n',
                'driver/rmt_types.h': '''#pragma once
#include <cstdint>
union rmt_symbol_word_t {
 struct {uint32_t duration0:15,level0:1,duration1:15,level1:1;};
 uint32_t val;
};
using rmt_channel_handle_t=void*;
using rmt_encoder_handle_t=void*;
''',
                'driver/rmt_encoder.h': '''#pragma once
#include "driver/rmt_types.h"
struct rmt_copy_encoder_config_t {};
inline int rmt_new_copy_encoder(const rmt_copy_encoder_config_t*,rmt_encoder_handle_t* out){*out=(void*)2;return 0;}
''',
                'driver/rmt_tx.h': '''#pragma once
#include <cstddef>
#include "esp_err.h"
#include "driver/rmt_types.h"
constexpr int RMT_CLK_SRC_DEFAULT=0;
struct rmt_tx_channel_config_t {int gpio_num,clk_src,resolution_hz,mem_block_symbols,trans_queue_depth;};
struct rmt_carrier_config_t {int frequency_hz;float duty_cycle;};
struct rmt_transmit_config_t {};
extern int tx_error,wait_error,tx_calls,wait_calls,stop_calls,critical_depth;
extern bool rx_enabled;
extern const rmt_symbol_word_t* pending_symbols;
inline int rmt_new_tx_channel(const rmt_tx_channel_config_t* cfg,rmt_channel_handle_t* out){
 assert(cfg->resolution_hz==1000000 && cfg->mem_block_symbols==48);*out=(void*)1;return 0;}
inline int rmt_apply_carrier(void*,const rmt_carrier_config_t* cfg){assert(cfg->frequency_hz==38000);return 0;}
inline int rmt_enable(void*){return 0;}
inline int rmt_disable(void*){++stop_calls;pending_symbols=nullptr;return 0;}
inline int rmt_transmit(void*,void*,const void* data,size_t,const rmt_transmit_config_t*){
 assert(!rx_enabled && critical_depth==0);++tx_calls;
 if(tx_error==0)pending_symbols=static_cast<const rmt_symbol_word_t*>(data);
 return tx_error;}
inline int rmt_tx_wait_all_done(void*,int timeout){
 assert(timeout==-1 && !rx_enabled && critical_depth==0);++wait_calls;
 assert(pending_symbols && pending_symbols[0].duration0>0);
 if(wait_error==0)pending_symbols=nullptr;
 return wait_error;}
''',
                'device_common/system/app_log.h': '#pragma once\n#define LOGI(...) ((void)0)\n#define LOGW(...) ((void)0)\n#define LOGE(...) ((void)0)\n#define LOGD(...) ((void)0)\n',
                'device_common/storage/nvs_store.h': '''#pragma once
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>
struct NvsStore {
 inline static std::map<std::string,std::vector<unsigned char>> blobs;
 inline static bool fail_read=false,fail_write=false;
 inline static int reads=0,writes=0;
 bool open(const char*){return true;}
 std::string readString(const char*,const char* def){return def;}
 int readInt32(const char*,int def){return def;}
 bool readBool(const char*,bool def){return def;}
 void writeString(const char*,const char*){}
 void writeInt32(const char*,int){}
 void writeBool(const char*,bool){}
 size_t blobSize(const char* key){return blobs[key].size();}
 size_t readBlob(const char* key,void* out,size_t capacity){++reads;
   if(fail_read)return 0;
   auto& b=blobs[key];assert(b.size()<=capacity);memcpy(out,b.data(),b.size());return b.size();}
 size_t writeBlob(const char* key,const void* in,size_t size){++writes;
   if(fail_write)return 0;
   const auto* p=static_cast<const unsigned char*>(in);blobs[key]={p,p+size};return size;}
};
''',
            }
            for name, content in headers.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(content)
            (root / 'test.cpp').write_text(r'''
#include <cassert>
#include "app/ir_learning.h"
#include "settings/ir_storage.h"
int64_t clock_us=0;
int critical_depth=0,tx_error=0,wait_error=0,tx_calls=0,wait_calls=0,stop_calls=0;
bool rx_enabled=false,rx_high=true;
void (*rx_handler)(void*)=nullptr;void* rx_arg=nullptr;
const rmt_symbol_word_t* pending_symbols=nullptr;
const IrData frame={3500,1700,450,450,450,1300,450,450,450};
void edge(int64_t time,bool high){assert(critical_depth==0);clock_us=time;rx_high=high;if(rx_enabled)rx_handler(rx_arg);}
void emit(const IrData& data){edge(clock_us+1000,false);bool high=true;
 for(auto duration:data){edge(clock_us+duration,high);high=!high;}}
void quiet(){clock_us+=IrCapture::kQuietUs;}

int main(){
 IRRemote remote;remote.begin(1,2);IrData out;
 // Ignore a leading rising edge and consume each complete frame exactly once.
 edge(100,true);assert(!remote.receive(out));emit(frame);
 clock_us+=39999;assert(!remote.receive(out));clock_us+=60001;
 assert(remote.receive(out)&&out==frame);assert(!remote.receive(out));
 // A second frame after a gap is a repeat; it must not append to the first.
 emit(frame);clock_us+=50000;emit(frame);quiet();
 assert(remote.receive(out)&&out==frame);
 // Reject a truncated frame, duplicate level (missed edge), overflow and noise.
 for(auto broken : {IrData{500,500},IrData(8,500),IrData(801,500)}){
   emit(broken);quiet();assert(!remote.receive(out));}
 emit(frame);edge(clock_us+10,true);quiet();assert(!remote.receive(out));
 emit(frame);quiet();assert(remote.receive(out));
 // No 32-bit microsecond wrap after long uptime.
 clock_us=(int64_t{1}<<33);remote.clear();emit(frame);quiet();assert(remote.receive(out)&&out==frame);
 // A frozen ready frame survives further ISR edges until consumed.
 IrCapture capture;capture.reset(0);int64_t t=1;capture.onEdge(t,false);bool high=true;
 for(auto d:frame){t+=d;capture.onEdge(t,high);high=!high;}
 assert(capture.ready(t+100000));capture.onEdge(t+101000,false);
 assert(capture.size()==frame.size());

 assert(!isIrDataEqual({},{}));assert(isIrDataEqual(frame,frame));
 assert(!isValidIrData(IrData(9,0)) && !isValidIrData(IrData(800,1)));
 // Invalid signals never reach hardware. Payload stays alive through wait.
 int count=tx_calls;assert(remote.send({})==ESP_ERR_INVALID_ARG&&tx_calls==count);
 assert(remote.send(frame)==ESP_OK&&rx_enabled&&pending_symbols==nullptr);
 remote.clear(); // starting learning must not bypass the self echo guard
 emit(frame);quiet();assert(!remote.receive(out)); // self echo guard
 emit(frame);quiet();assert(remote.receive(out));
 tx_error=ESP_FAIL;int waits=wait_calls;
 assert(remote.send(frame)==ESP_FAIL&&rx_enabled&&wait_calls==waits);tx_error=0;
 wait_error=ESP_FAIL;assert(remote.send(frame)==ESP_FAIL&&stop_calls==1&&rx_enabled&&pending_symbols==nullptr);
 wait_error=0;assert(remote.send(frame)==ESP_OK);quiet();

 NvsStore n;IrData old=frame;out=old;
 for(size_t bytes : {size_t{0},size_t{3},size_t{16},size_t{1600},size_t{100000}}){
   NvsStore::blobs["bad"]=std::vector<unsigned char>(bytes,1);
   int reads=NvsStore::reads;
   assert(!loadIrData(n,"bad",out)&&out==old);
   if(bytes!=16)assert(NvsStore::reads==reads);
 }
 assert(saveIrData(n,"good",frame));out.clear();assert(loadIrData(n,"good",out)&&out==frame);
 NvsStore::fail_read=true;assert(!loadIrData(n,"good",out)&&out==frame);NvsStore::fail_read=false;
 NvsStore::blobs["bad"]=std::vector<unsigned char>(18,0);assert(!loadIrData(n,"bad",out));
 assert(!saveIrData(n,"good",IrData(9,0)));out.clear();assert(loadIrData(n,"good",out)&&out==frame);

 SmartLightSettings settings;SmartLightSettingsStore store;assert(store.begin());
 settings.ir_data_light_on=old;IrLearning learning(remote,settings,store);
 using Status=IrLearning::Status;
 assert(!learning.request(static_cast<IrSlot>(99),clock_us/1000,true));
 for(auto slot : {IrSlot::kOn,IrSlot::kOff,IrSlot::kNight}){
   assert(learning.request(slot,clock_us/1000,true));
   assert(!learning.request(slot,clock_us/1000,false));
   assert(!learning.poll(clock_us/1000,out)&&learning.status()==Status::kListening);
   emit(frame);quiet();assert(!learning.poll(clock_us/1000,out));
   assert(learning.status()==Status::kSucceeded);
   assert(!learning.request(slot,clock_us/1000,false)); // reserve HTTP result
   learning.acknowledge();assert(learning.status()==Status::kIdle);
 }
 assert(settings.ir_data_light_on==frame&&settings.ir_data_light_off==frame&&settings.ir_data_night==frame);
 emit(frame);quiet();assert(learning.poll(clock_us/1000,out)&&out==frame); // normal input
 auto replacement=frame;replacement[0]=3000;
 NvsStore::fail_write=true;
 assert(learning.request(IrSlot::kOn,clock_us/1000,false));assert(!learning.fromWeb());
 learning.poll(clock_us/1000,out);emit(replacement);quiet();learning.poll(clock_us/1000,out);
 assert(learning.status()==Status::kSaveFailed&&settings.ir_data_light_on==frame);
 NvsStore::fail_write=false;learning.acknowledge();
 assert(learning.request(IrSlot::kOn,clock_us/1000,true));
 clock_us+=10000000;learning.poll(clock_us/1000,out);
 assert(learning.status()==Status::kTimedOut&&settings.ir_data_light_on==frame);learning.acknowledge();
 // Cancel before and after starting: release the mailbox and discard partial RX.
 for(int start=0;start<2;++start){
   assert(learning.request(IrSlot::kOn,clock_us/1000,true));
   if(start)learning.poll(clock_us/1000,out);
   emit(frame);learning.cancel();assert(!learning.poll(clock_us/1000,out));quiet();
   assert(learning.status()==Status::kIdle&&!learning.poll(clock_us/1000,out));
 }
 assert(critical_depth==0);
}
''')
            sources = ['drivers/ir_remote.cpp', 'drivers/ir_signal.cpp',
                       'drivers/ir_capture.cpp', 'drivers/ir_waveform.cpp',
                       'settings/ir_storage.cpp', 'settings/smart_light_settings.cpp',
                       'app/ir_learning.cpp']
            executable = root / 'test'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-g',
                            '-I'+str(root), '-I'+str(MAIN), str(root/'test.cpp'),
                            *[str(MAIN / name) for name in sources],
                            '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True,
                           env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
