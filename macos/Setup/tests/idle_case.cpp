// SPDX-License-Identifier: MIT
// Exercise the actual lease lifetime over a process-local anonymous XPC
// connection. No system registration, disk identifier or administrator access.
#define main diskBridgeUnusedBrokerEntryPoint
#include "Access.cpp"
#undef main
#include <cstdio>

int main(){
    if(!getuid() || geteuid()!=getuid())return 1;
    auto queue=dispatch_get_main_queue();
    auto listener=xpc_connection_create(nullptr,queue);
    if(!listener)return 2;
    xpc_connection_set_event_handler(listener,^(xpc_object_t peer){direct::acceptConnection(peer);});
    xpc_connection_activate(listener);
    auto endpoint=xpc_endpoint_create(listener);
    if(!endpoint)return 3;
    auto client=xpc_connection_create_from_endpoint(endpoint);
    xpc_release(endpoint);
    if(!client)return 4;
    xpc_connection_set_event_handler(client,^(xpc_object_t){});
    xpc_connection_activate(client);
    direct::scheduleIdleExit();
    auto message=xpc_dictionary_create_empty();
    xpc_connection_send_message_with_reply(client,message,queue,^(xpc_object_t reply){
        if(xpc_get_type(reply)!=XPC_TYPE_DICTIONARY || xpc_dictionary_get_int64(reply,"errno")!=EACCES)
            exit(5);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,16*NSEC_PER_SEC),queue,^{
            if(direct::activity.idle(direct::activity.ticket()))exit(6);
            puts("PASS anonymous peer denied and active lease preserved across idle deadline");
            fflush(stdout);
            xpc_connection_cancel(client);
            xpc_release(client);
        });
    });
    xpc_release(message);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,36*NSEC_PER_SEC),queue,^{exit(7);});
    dispatch_main();
}
