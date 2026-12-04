// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>
namespace native_settings {
struct InputSource {std::string id,label;bool operator==(const InputSource& b)const{return id==b.id&&label==b.label;}};
struct BluetoothDevice {std::string address,label;int profile=0,state=0;bool operator==(const BluetoothDevice& b)const{return address==b.address&&label==b.label&&profile==b.profile&&state==b.state;}};
enum class BroadcastStandard { Unknown, DVB, ATSC, ISDB };
enum class ChannelAttribute { Lock, Skip, Favourite };
struct BroadcastChannel {std::string uid,label;BroadcastStandard standard=BroadcastStandard::Unknown;bool locked=false,skipped=false,favourite=false;};
struct TuningChannel {std::string id,label;bool operator==(const TuningChannel& b)const{return id==b.id&&label==b.label;}};
enum class TunerProfile { Unqualified, AustralianDvbt };
inline const char* wirelessSecurityName(int type){
 switch(type){case 0:return "Open";case 1:case 4:return "WEP (legacy)";case 2:case 5:return "WPA personal";case 3:case 6:return "WPA2 personal";case 8:return "WPA/WPA2 personal";case 9:return "WPA3 personal";case 10:return "WPA-SHA256";case 13:return "WPA3/H2E";default:return "Unsupported";}
}
inline bool supportedWirelessSecurity(int type){return type==0||type==1||type==2||type==3||type==4||type==5||type==6||type==8||type==9||type==10||type==13;}
// Attribute operation IDs are not the status bit masks. SDK and wizard callers
// use these different namespaces; never substitute the *_IS_LOCKED masks.
inline int channelAttributeCode(BroadcastStandard standard,ChannelAttribute attribute){
 if(standard==BroadcastStandard::DVB)return attribute==ChannelAttribute::Lock?16:-1;
 if(standard==BroadcastStandard::ATSC)return attribute==ChannelAttribute::Lock?2:attribute==ChannelAttribute::Skip?1:attribute==ChannelAttribute::Favourite?0:-1;
 if(standard==BroadcastStandard::ISDB)return attribute==ChannelAttribute::Lock?1:attribute==ChannelAttribute::Skip?0:-1;
 return -1;
}
}
