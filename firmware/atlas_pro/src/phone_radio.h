// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_signals.h"
#include <atomic>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_gap_ble_api.h>
#include <esp_gatts_api.h>
#include <esp_gatt_common_api.h>

// The controller belongs to this transport only during a window. Bluedroid
// serializes GAP/GATT callbacks. Publish the completed reply once, by value,
// to the application task. The callbacks never touch the display or the trip.
namespace badge::phone::radio {
static constexpr uint8_t uuid[]={0x31,0xc6,0x13,0x19,0xa0,0x66,0xa6,0x98,0x6e,0x47,0xb9,0xbc,0x00,0xf1,0xa1,0x78};
static constexpr uint8_t Auth=ESP_LE_AUTH_REQ_SC_MITM_BOND;
static SignalQueue* queue=nullptr;
static Request request;
static Reply reply;
static esp_bd_addr_t peer;
static esp_gatt_if_t server;
static uint16_t connection,handle;
static std::atomic<bool> closing{false},connected{false},advertising{false},failed{false},done{false};
static std::atomic<bool> confirmed{false},bonded{false},gone{false},removed{false};
static std::atomic<int> number{-1},authReport{-1};
static bool active=false;
static uint32_t started;
static std::atomic<uint32_t> advertisedAt{0},connectedAt{0},requestedAt{0};
// The app task installs a one-shot recorder after successful start.
static void (*onStop)(LinkEnd)=nullptr;
inline void check(esp_err_t err){if(err!=ESP_OK)failed=true;}
inline void gap(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t* p){
    if(event==ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT){advertising=false;return;}
    if(closing)return;
    auto& sec=p->ble_security;
    switch(event){
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT:{
        if(p->adv_data_raw_cmpl.status!=ESP_BT_STATUS_SUCCESS){failed=true;break;}
        esp_ble_adv_params_t params{};
        params.adv_int_min=160;params.adv_int_max=192;params.adv_type=ADV_TYPE_IND;
        params.own_addr_type=BLE_ADDR_TYPE_PUBLIC;params.channel_map=ADV_CHNL_ALL;
        params.adv_filter_policy=ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
        check(esp_ble_gap_start_advertising(&params));break;
    }
    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT:
        if(p->adv_start_cmpl.status==ESP_BT_STATUS_SUCCESS){advertisedAt=millis();advertising=true;}
        else failed=true;
        break;
    case ESP_GAP_BLE_SEC_REQ_EVT:
        // New pairing is available only on the explicit pairing page. A
        // returning central encrypts with its existing long-term key.
        check(esp_ble_gap_security_rsp(sec.ble_req.bd_addr,request.kind==Pair && !bonded));break;
    case ESP_GAP_BLE_NC_REQ_EVT:
        if(request.kind!=Pair || !connected || confirmed || number>=0 ||
           memcmp(peer,sec.key_notif.bd_addr,6) || sec.key_notif.passkey>999999){
            esp_ble_confirm_reply(sec.key_notif.bd_addr,false);failed=true;
        }else number=int(sec.key_notif.passkey);
        break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
        authReport=sec.auth_cmpl.success?0:int(sec.auth_cmpl.fail_reason)+1;
        if(!sec.auth_cmpl.success)failed=true;
        else if(request.kind==Pair){
            if(!confirmed || (sec.auth_cmpl.auth_mode&Auth)!=Auth)failed=true;
            else bonded=true;
        }
        break;
    case ESP_GAP_BLE_REMOVE_BOND_DEV_COMPLETE_EVT:
        if(p->remove_bond_dev_cmpl.status==ESP_BT_STATUS_SUCCESS)removed=true;else failed=true;
        break;
    default:break;
    }
}
inline void gatt(esp_gatts_cb_event_t event,esp_gatt_if_t iface,esp_ble_gatts_cb_param_t* p){
    if(event==ESP_GATTS_DISCONNECT_EVT){
        if(connected && p->disconnect.conn_id==connection){connected=false;gone=true;}
        return;
    }
    if(closing)return;
    switch(event){
    case ESP_GATTS_REG_EVT:{
        if(p->reg.status!=ESP_GATT_OK){failed=true;break;}
        server=iface;
        esp_gatt_srvc_id_t service{};service.is_primary=true;
        service.id.uuid.len=ESP_UUID_LEN_128;memcpy(service.id.uuid.uuid.uuid128,uuid,16);
        check(esp_ble_gatts_create_service(iface,&service,4));break;
    }
    case ESP_GATTS_CREATE_EVT:{
        if(p->create.status!=ESP_GATT_OK){failed=true;break;}
        esp_bt_uuid_t attr{};attr.len=ESP_UUID_LEN_128;memcpy(attr.uuid.uuid128,uuid,16);attr.uuid.uuid128[12]++;
        esp_attr_control_t control{};control.auto_rsp=ESP_GATT_RSP_BY_APP;
        check(esp_ble_gatts_add_char(p->create.service_handle,&attr,
            ESP_GATT_PERM_READ_ENC_MITM|ESP_GATT_PERM_WRITE_ENC_MITM,
            ESP_GATT_CHAR_PROP_BIT_READ|ESP_GATT_CHAR_PROP_BIT_WRITE,nullptr,&control));break;
    }
    case ESP_GATTS_ADD_CHAR_EVT:
        if(p->add_char.status!=ESP_GATT_OK){failed=true;break;}
        handle=p->add_char.attr_handle;check(esp_ble_gatts_start_service(p->add_char.service_handle));break;
    case ESP_GATTS_START_EVT:{
        if(p->start.status!=ESP_GATT_OK){failed=true;break;}
        uint8_t data[]={2,1,6,17,7,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,8,9,'R','a','i','l',' ','S','3'};
        memcpy(data+5,uuid,16);check(esp_ble_gap_config_adv_data_raw(data,sizeof data));break;
    }
    case ESP_GATTS_CONNECT_EVT:
        if(connected || gone){esp_ble_gatts_close(iface,p->connect.conn_id);break;}
        connection=p->connect.conn_id;memcpy(peer,p->connect.remote_bda,6);
        connectedAt=millis();advertising=false;connected=true;
        check(esp_ble_set_encryption(peer,ESP_BLE_SEC_ENCRYPT_MITM));break;
    case ESP_GATTS_READ_EVT:{
        auto& r=p->read;
        if(!r.need_rsp)break;
        bool ok=connected && r.conn_id==connection && r.handle==handle && !r.offset && !failed &&
                (request.kind!=Pair || bonded);
        esp_gatt_rsp_t rsp{};rsp.attr_value.handle=r.handle;
        if(ok){
            rsp.attr_value.len=request.read(rsp.attr_value.value,requestedAt!=0);
            if(!requestedAt)requestedAt=millis();
        }
        check(esp_ble_gatts_send_response(iface,r.conn_id,r.trans_id,ok?ESP_GATT_OK:ESP_GATT_INSUF_AUTHORIZATION,&rsp));break;
    }
    case ESP_GATTS_WRITE_EVT:{
        auto& w=p->write;
        bool ok=w.need_rsp && !w.is_prep && !w.offset && w.conn_id==connection && w.handle==handle &&
            connected && !failed && (request.kind!=Pair || bonded);
        if(ok && queue && requestedAt && !reply.utcMs && w.len && w.value[0]==RollingBatch::Type)
            ok=queue->rolling.push(request,w.value,w.len,millis());
        else if(ok && queue && requestedAt && !reply.utcMs && w.len && w.value[0]>=0x2c)
            ok=queue->forecast.write(request,w.value,w.len);
        else if(ok && queue && requestedAt && !reply.utcMs && SignalFrame::valid(request,w.value,w.len))
            ok=queue->push(w.value,w.len,millis());
        else if(ok)ok=reply.take(request,w.value,w.len,millis());
        if(w.need_rsp)check(esp_ble_gatts_send_response(iface,w.conn_id,w.trans_id,ok?ESP_GATT_OK:ESP_GATT_INVALID_PDU,nullptr));
        if(ok && reply.complete)done=true;
        break;
    }
    default:break;
    }
}
inline void confirm(bool yes){
    if(!active || number.exchange(-1)<0 || !connected)return;
    confirmed=yes;check(esp_ble_confirm_reply(peer,yes));if(!yes)failed=true;
}
inline void stop(LinkEnd result=LinkEnd::Cancelled){
    if(!active)return;
    if(number>=0)confirm(false);
    closing=true;
    if(connected)esp_ble_gatts_close(server,connection);
    if(advertising)esp_ble_gap_stop_advertising();
    for(unsigned i=0;i<50 && (connected || advertising);++i)delay(10);
    if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_ENABLED)esp_bluedroid_disable();
    if(esp_bluedroid_get_status()==ESP_BLUEDROID_STATUS_INITIALIZED)esp_bluedroid_deinit();
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED)esp_bt_controller_disable();
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_INITED)esp_bt_controller_deinit();
    active=false;
    // The controller has released the queue. The app can now drain every
    // acknowledged motion frame, including a final write before a disconnect.
    if(onStop){onStop(result);onStop=nullptr;}
    Serial.printf("PHONE radio off ms=%u heap=%u controller=%d\n",millis()-started,ESP.getFreeHeap(),int(esp_bt_controller_get_status()));
}
inline bool start(Kind kind,bool forget=false,bool manual=false,SignalQueue* signals=nullptr,bool forecast=false,
                  bool nightReady=false,const NightMark* mark=nullptr){
    if(active || esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE)return false;
    queue=signals;if(queue)queue->reset();
    bool positions=queue && (kind==Locate || kind==CheckCache);
    active=true;started=millis();request={kind,esp_random(),manual,queue && kind==Locate,positions,forecast && queue,positions,kind==Locate && !manual};
    request.nightReady=nightReady;request.mark=mark;
    advertisedAt=0;connectedAt=0;requestedAt=0;reply={};number=-1;authReport=-1;
    closing=false;connected=false;advertising=false;failed=false;done=false;
    confirmed=false;bonded=false;gone=false;removed=false;
    esp_bt_controller_config_t cfg=BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    if(esp_bt_controller_init(&cfg)!=ESP_OK || esp_bt_controller_enable(ESP_BT_MODE_BLE)!=ESP_OK ||
       esp_bluedroid_init()!=ESP_OK || esp_bluedroid_enable()!=ESP_OK ||
       esp_ble_gap_register_callback(gap)!=ESP_OK){stop();return false;}
    // A smaller negotiated MTU uses the six-fragment format.
    if(request.forecast)esp_ble_gatt_set_local_mtu(247);
    int count=esp_ble_get_bond_device_num();
    Serial.printf("PHONE radio on kind=%d bonds=%d heap=%u largest=%u\n",kind,count,ESP.getFreeHeap(),ESP.getMaxAllocHeap());
    // Keep at most one authenticated bond. Clean up an interrupted first
    // pairing before the next explicit attempt, never on a background wake.
    if(forget || (kind==Pair && count>0)){
        while(count>0){
            esp_ble_bond_dev_t entry{};int n=1;removed=false;
            if(esp_ble_get_bond_device_list(&n,&entry)!=ESP_OK || n!=1 ||
               esp_ble_remove_bond_device(entry.bd_addr)!=ESP_OK)break;
            for(unsigned i=0;i<100 && !removed && !failed;++i)delay(10);
            if(!removed || esp_ble_get_bond_device_num()>=count)break;
            count=esp_ble_get_bond_device_num();
        }
        if(forget || count){stop();return count==0;}
    }
    if(count!=(kind==Pair?0:1)){stop();return false;}
    auto set=[](esp_ble_sm_param_t k,uint8_t v){check(esp_ble_gap_set_security_param(k,&v,1));};
    set(ESP_BLE_SM_AUTHEN_REQ_MODE,Auth);set(ESP_BLE_SM_IOCAP_MODE,ESP_IO_CAP_IO);
    set(ESP_BLE_SM_MAX_KEY_SIZE,16);set(ESP_BLE_SM_MIN_KEY_SIZE,16);
    set(ESP_BLE_SM_ONLY_ACCEPT_SPECIFIED_SEC_AUTH,ESP_BLE_ONLY_ACCEPT_SPECIFIED_AUTH_ENABLE);
    set(ESP_BLE_SM_SET_INIT_KEY,ESP_BLE_ENC_KEY_MASK|ESP_BLE_ID_KEY_MASK);
    set(ESP_BLE_SM_SET_RSP_KEY,ESP_BLE_ENC_KEY_MASK|ESP_BLE_ID_KEY_MASK);
    check(esp_ble_gap_set_device_name("Rail S3"));check(esp_ble_gatts_register_callback(gatt));
    check(esp_ble_gatts_app_register(0x41));
    if(failed){stop();return false;}
    return true;
}
}
