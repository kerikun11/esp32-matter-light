"""Run the real history HTTP handler with a small HTTP transport stub."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

MAIN = Path(__file__).resolve().parents[1] / 'main'


class HistoryHttpTests(unittest.TestCase):
    def test_pagination_validation_and_restart(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root/'device_common/system').mkdir(parents=True)
            (root/'device_common/system/lockable.h').write_text('#include <mutex>\nusing Mutex=std::recursive_mutex;\nusing Lock=std::lock_guard<Mutex>;\n')
            (root/'esp_timer.h').write_text('#include <cstdint>\ninline int64_t esp_timer_get_time(){return 600123000;}\n')
            (root/'esp_http_server.h').write_text(r'''
#pragma once
#include <cassert>
#include <cstring>
#include <string>
using esp_err_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1,ESP_ERR_NOT_FOUND=1,HTTPD_400_BAD_REQUEST=400,HTTP_GET=0;
#define ESP_ERROR_CHECK(x) assert((x)==ESP_OK)
struct httpd_req_t { std::string query,body,status="200 OK"; };
using httpd_handle_t=void*;
struct httpd_uri_t { const char* uri; int method; esp_err_t (*handler)(httpd_req_t*); void* user_ctx; };
inline esp_err_t (*registered)(httpd_req_t*);
inline int httpd_register_uri_handler(void*, const httpd_uri_t* uri) { registered=uri->handler; return 0; }
inline size_t httpd_req_get_url_query_len(httpd_req_t* r){return r->query.size();}
inline int httpd_req_get_url_query_str(httpd_req_t* r,char* b,size_t n){if(r->query.size()>=n)return -1;strcpy(b,r->query.c_str());return 0;}
inline int httpd_query_key_value(const char* q,const char* k,char* b,size_t n){
 std::string query=q,key=std::string(k)+"="; size_t start=0;
 while(start<query.size()) {auto end=query.find('&',start); auto part=query.substr(start,end-start);
 if(part.rfind(key,0)==0){auto value=part.substr(key.size());if(value.size()>=n)return -1;strcpy(b,value.c_str());return 0;}
 if(end==std::string::npos)break;start=end+1; }
 return ESP_ERR_NOT_FOUND;
}
inline int httpd_resp_send_err(httpd_req_t* r,int,const char* b){r->status="400";r->body=b;return 0;}
inline int httpd_resp_set_status(httpd_req_t* r,const char* s){r->status=s;return 0;}
inline int httpd_resp_sendstr(httpd_req_t* r,const char* s){r->body=s;return 0;}
inline int httpd_resp_set_type(httpd_req_t*,const char*){return 0;}
inline int httpd_resp_set_hdr(httpd_req_t*,const char*,const char*){return 0;}
inline int httpd_resp_send_chunk(httpd_req_t* r,const char* b,size_t n){if(b)r->body.append(b,n);return 0;}
''')
            (root/'test.cpp').write_text(r'''
#include <iostream>
#include "app/light_history.h"
#include "http/light_history_http.h"
int main(int argc,char** argv){
 auto& h=LightHistory::instance();h.begin(42);
 for(int i=0;i<600;++i){HistoryEvent e;e.time_ms=i*1000;e.snapshot.brightness=55;h.append(e);}
 registerLightHistory(nullptr);httpd_req_t request;request.query=argc>1?argv[1]:"";
 assert(registered(&request)==0);std::cout<<request.status<<"\n"<<request.body;
}
''')
            exe=root/'test'
            subprocess.run(['g++','-std=c++17','-I'+str(root),'-I'+str(MAIN),str(root/'test.cpp'),
                            str(MAIN/'app/light_history.cpp'),str(MAIN/'http/light_history_http.cpp'),'-o',str(exe)],check=True)
            def call(query):
                status,body=subprocess.check_output([str(exe),query],text=True).split('\n',1)
                return status, json.loads(body) if status=='200 OK' else body
            status,page=call('')
            self.assertEqual(status,'200 OK')
            self.assertEqual(page['uptime_ms'],600123)
            self.assertEqual((page['oldest'],page['latest'],page['overwritten']),(89,600,88))
            self.assertTrue(page['gap'])
            self.assertEqual(len(page['events']),32)
            self.assertEqual(page['events'][0]['brightness'],55)
            _,page=call('after=120&through=125&limit=32&boot_id=42')
            self.assertEqual([e['seq'] for e in page['events']],list(range(121,126)))
            self.assertFalse(page['gap'])
            for query in ['limit=0','limit=33','after=-1','after=4294967296','limit=abc','after=','x='+'a'*200]:
                self.assertEqual(call(query)[0],'400',query)
            self.assertEqual(call('boot_id=41')[0],'409 Conflict')
            self.assertEqual(call('after=4294967295')[1]['events'],[])
