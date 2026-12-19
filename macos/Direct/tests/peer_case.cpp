// SPDX-License-Identifier: MIT
#include "check.hpp"
#include <xpc/xpc.h>
#include <iostream>
#include <unistd.h>

#if __has_include("Peer.hpp")
#include "Peer.hpp"
using namespace direct;

static bool reply(xpc_endpoint_t endpoint,const std::string &hash, bool expected) {
    auto c=xpc_connection_create_from_endpoint(endpoint);
    CHECK(c);
    CHECK(pin(c,"app.diskbridge.test.peer",hash));
    xpc_connection_set_event_handler(c, ^(xpc_object_t){});
    xpc_connection_activate(c);
    auto msg=xpc_dictionary_create_empty();
    auto r=xpc_connection_send_message_with_reply_sync(c,msg);
    CHECK(r);
    const auto ok=expected ? xpc_get_type(r)==XPC_TYPE_DICTIONARY && xpc_dictionary_get_bool(r,"accepted")
                           : r==XPC_ERROR_PEER_CODE_SIGNING_REQUIREMENT;
    if(!ok) {
        auto d=xpc_copy_description(r);
        std::cerr<<d<<"\n";
        free(d);
    }
    xpc_release(r);
    xpc_release(msg);
    xpc_connection_cancel(c);
    xpc_release(c);
    return ok;
}
int main(int argc,char**argv) {
    alarm(10);
    CHECK(argc==2);
    std::string hash=argv[1];
    CHECK(!validHash("") && !validHash("0") && validHash(hash));
    CHECK(!validHash(std::string(39,'0')+"z"));
    auto listener=xpc_connection_create(nullptr,nullptr);
    CHECK(listener && pin(listener,"app.diskbridge.test.peer",hash));
    xpc_connection_set_event_handler(listener,^(xpc_object_t o){
        if(xpc_get_type(o)!=XPC_TYPE_CONNECTION)return;
        auto peer=static_cast<xpc_connection_t>(o);
        xpc_connection_set_event_handler(peer,^(xpc_object_t r){
            if(xpc_get_type(r)!=XPC_TYPE_DICTIONARY)return;
            auto a=xpc_dictionary_create_reply(r);
            if(!a)return;
            xpc_dictionary_set_bool(a,"accepted",true);
            xpc_connection_send_message(peer,a);
            xpc_release(a);
        });
        xpc_connection_activate(peer);
    });
    xpc_connection_activate(listener);
    auto ep=xpc_endpoint_create(listener);
    CHECK(ep);
    CHECK(reply(ep,hash,true));
    hash[0]=hash[0]=='1'?'0':'1';
    CHECK(reply(ep,hash,false));
    xpc_release(ep);
    xpc_connection_cancel(listener);
    xpc_release(listener);
    std::cout<<"PASS ad hoc XPC with pinned worker ID and CDHash, changed binary rejected\n";
}
#else
int main(){std::cerr<<"FAIL no ad hoc XPC identity pinning\n";return 1;}
#endif
