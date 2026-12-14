// Exercise the production resolve SPIR-V on Vulkan CPU with synthetic frame/depth inputs.
// This is an off-console regression check, not a visual PS5 acceptance test.
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#define VK_CHECK(call) do { auto r=(call); if(r!=VK_SUCCESS) throw std::runtime_error(std::string(#call)+": "+std::to_string(r)); } while(0)
constexpr uint32_t W=512,H=512,RW=342,RH=342,RN=2560u*1440u,MN=120u*2160u;
constexpr float SCALE=1.5f;
using V4=std::array<float,4>;
struct Buffer { VkBuffer b{}; VkDeviceMemory m{}; VkDeviceSize size{}; };
struct Image { VkImage i{}; VkDeviceMemory m{}; VkImageView v{}; uint32_t w,h; VkFormat format; };
struct PC { uint32_t seq,ntimes; float t0,t1,t; uint32_t half_,hud_mask,stale,rw,rh; float s,vib,con; };
using H4=std::array<uint16_t,4>;
struct Scene { std::vector<V4> a,b; std::vector<H4> lvl; std::vector<uint32_t> snap,keys,masks; std::array<uint32_t,256> tags; std::vector<uint8_t> expected; uint32_t flags=0; };

class Context {
public:
 VkInstance instance{}; VkPhysicalDevice gpu{}; VkDevice device{}; VkQueue queue{};
 uint32_t family{}; VkCommandPool pool{}; VkSampler sampler{};
 Context() {
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion=VK_API_VERSION_1_1;
  VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ic.pApplicationInfo=&app;
  VK_CHECK(vkCreateInstance(&ic,nullptr,&instance));
  uint32_t n=0; VK_CHECK(vkEnumeratePhysicalDevices(instance,&n,nullptr)); if(!n)throw std::runtime_error("No Vulkan device");
  std::vector<VkPhysicalDevice> gpus(n);VK_CHECK(vkEnumeratePhysicalDevices(instance,&n,gpus.data()));gpu=gpus[0];
  VkPhysicalDeviceProperties prop{};vkGetPhysicalDeviceProperties(gpu,&prop);std::cerr<<"Vulkan device: "<<prop.deviceName<<"\n";
  vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);std::vector<VkQueueFamilyProperties> props(n);vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,props.data());
  while(family<n && !(props[family].queueFlags&VK_QUEUE_COMPUTE_BIT))family++;assert(family<n);
  float priority=1;VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qc.queueFamilyIndex=family;qc.queueCount=1;qc.pQueuePriorities=&priority;
  VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qc;
  VkPhysicalDeviceFeatures available{},enabled{};vkGetPhysicalDeviceFeatures(gpu,&available);enabled.shaderStorageImageExtendedFormats=available.shaderStorageImageExtendedFormats;dc.pEnabledFeatures=&enabled;
  VK_CHECK(vkCreateDevice(gpu,&dc,nullptr,&device));vkGetDeviceQueue(device,family,0,&queue);
  VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pc.queueFamilyIndex=family;VK_CHECK(vkCreateCommandPool(device,&pc,nullptr,&pool));
  VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sc.magFilter=sc.minFilter=VK_FILTER_LINEAR;
  sc.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sc.maxLod=0;
  VK_CHECK(vkCreateSampler(device,&sc,nullptr,&sampler));
 }
 ~Context(){vkDeviceWaitIdle(device);vkDestroySampler(device,sampler,nullptr);vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);vkDestroyInstance(instance,nullptr);}
 uint32_t memory(uint32_t bits,VkMemoryPropertyFlags flags){VkPhysicalDeviceMemoryProperties p;vkGetPhysicalDeviceMemoryProperties(gpu,&p);for(uint32_t j=0;j<p.memoryTypeCount;j++)if((bits&(1u<<j))&&(p.memoryTypes[j].propertyFlags&flags)==flags)return j;throw std::runtime_error("No memory type");}
 Buffer buffer(size_t size,VkBufferUsageFlags usage,const void* data=nullptr){
  Buffer b;b.size=size;VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};ci.size=size;ci.usage=usage;VK_CHECK(vkCreateBuffer(device,&ci,nullptr,&b.b));
  VkMemoryRequirements req;vkGetBufferMemoryRequirements(device,b.b,&req);VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=memory(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);VK_CHECK(vkAllocateMemory(device,&ai,nullptr,&b.m));VK_CHECK(vkBindBufferMemory(device,b.b,b.m,0));
  if(data){void* p;VK_CHECK(vkMapMemory(device,b.m,0,size,0,&p));memcpy(p,data,size);vkUnmapMemory(device,b.m);}return b;
 }
 Image image(uint32_t w,uint32_t h,VkFormat format,VkImageUsageFlags usage){
  Image i{};i.w=w;i.h=h;i.format=format;VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};ci.imageType=VK_IMAGE_TYPE_2D;ci.format=format;ci.extent={w,h,1};ci.mipLevels=ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;ci.tiling=VK_IMAGE_TILING_OPTIMAL;ci.usage=usage;
  VK_CHECK(vkCreateImage(device,&ci,nullptr,&i.i));VkMemoryRequirements req;vkGetImageMemoryRequirements(device,i.i,&req);VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=memory(req.memoryTypeBits,0);VK_CHECK(vkAllocateMemory(device,&ai,nullptr,&i.m));VK_CHECK(vkBindImageMemory(device,i.i,i.m,0));
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};vi.image=i.i;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};VK_CHECK(vkCreateImageView(device,&vi,nullptr,&i.v));return i;
 }
 void destroy(Buffer b){vkDestroyBuffer(device,b.b,nullptr);vkFreeMemory(device,b.m,nullptr);}
 void destroy(Image i){vkDestroyImageView(device,i.v,nullptr);vkDestroyImage(device,i.i,nullptr);vkFreeMemory(device,i.m,nullptr);}
 std::vector<uint8_t> run(const std::string& spv,const Scene& s){
  std::array<Image,4> images{image(W,H,VK_FORMAT_R32G32B32A32_SFLOAT,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT),
    image(W,H,VK_FORMAT_R32G32B32A32_SFLOAT,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT),
    image(RW,RH,VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT),
    image(W,H,VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT)};
  std::array<Buffer,3> uploads{buffer(s.a.size()*sizeof(V4),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,s.a.data()),buffer(s.b.size()*sizeof(V4),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,s.b.data()),buffer(s.lvl.size()*sizeof(H4),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,s.lvl.data())};
  std::array<Buffer,4> buffers{buffer(s.keys.size()*4,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,s.keys.data()),buffer(s.snap.size()*4,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,s.snap.data()),buffer(sizeof(s.tags),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,s.tags.data()),buffer(s.masks.size()*4,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,s.masks.data())};
  auto out=buffer(W*H*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
  std::array<VkDescriptorSetLayoutBinding,8> binding{};
  for(uint32_t j=0;j<8;j++){binding[j].binding=j;binding[j].descriptorCount=1;binding[j].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;binding[j].descriptorType=j<2?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:(j==2||j==6)?VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;}
  VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};lc.bindingCount=8;lc.pBindings=binding.data();VkDescriptorSetLayout layout;VK_CHECK(vkCreateDescriptorSetLayout(device,&lc,nullptr,&layout));
  VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(PC)};VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&layout;plc.pushConstantRangeCount=1;plc.pPushConstantRanges=&range;VkPipelineLayout pl;VK_CHECK(vkCreatePipelineLayout(device,&plc,nullptr,&pl));
  std::ifstream file(spv,std::ios::binary|std::ios::ate);if(!file)throw std::runtime_error("Cannot read "+spv);size_t bytes=file.tellg();file.seekg(0);std::vector<uint32_t> words(bytes/4);file.read((char*)words.data(),bytes);
  VkShaderModuleCreateInfo smc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};smc.codeSize=bytes;smc.pCode=words.data();VkShaderModule sm;VK_CHECK(vkCreateShaderModule(device,&smc,nullptr,&sm));
  VkComputePipelineCreateInfo pic{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};pic.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};pic.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pic.stage.module=sm;pic.stage.pName="main";pic.layout=pl;VkPipeline pipeline;VK_CHECK(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pic,nullptr,&pipeline));
  std::array<VkDescriptorPoolSize,3> poolSize{{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,2},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,4}}};
  VkDescriptorPoolCreateInfo dpc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};dpc.maxSets=1;dpc.poolSizeCount=3;dpc.pPoolSizes=poolSize.data();VkDescriptorPool dp;VK_CHECK(vkCreateDescriptorPool(device,&dpc,nullptr,&dp));VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};dai.descriptorPool=dp;dai.descriptorSetCount=1;dai.pSetLayouts=&layout;VkDescriptorSet ds;VK_CHECK(vkAllocateDescriptorSets(device,&dai,&ds));
  std::array<VkDescriptorImageInfo,4> ii{};for(int j=0;j<4;j++){ii[j].sampler=j<2?sampler:VK_NULL_HANDLE;ii[j].imageView=images[j].v;ii[j].imageLayout=VK_IMAGE_LAYOUT_GENERAL;}
  std::array<VkDescriptorBufferInfo,4> bi{};for(int j=0;j<4;j++)bi[j]={buffers[j].b,0,buffers[j].size};std::array<VkWriteDescriptorSet,8> writes{};
  for(uint32_t j=0;j<8;j++){auto& w=writes[j];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=ds;w.dstBinding=j;w.descriptorCount=1;w.descriptorType=binding[j].descriptorType;if(j<=2)w.pImageInfo=&ii[j];else if(j==6)w.pImageInfo=&ii[3];else w.pBufferInfo=&bi[j==7?3:j-3];}
  vkUpdateDescriptorSets(device,8,writes.data(),0,nullptr);
  VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};cai.commandPool=pool;cai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cai.commandBufferCount=1;VkCommandBuffer cmd;VK_CHECK(vkAllocateCommandBuffers(device,&cai,&cmd));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};VK_CHECK(vkBeginCommandBuffer(cmd,&begin));
  std::array<VkImageMemoryBarrier,4> barriers{};for(int j=0;j<4;j++){auto& b=barriers[j];b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;b.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;b.newLayout=VK_IMAGE_LAYOUT_GENERAL;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=images[j].i;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};b.dstAccessMask=j<3?VK_ACCESS_TRANSFER_WRITE_BIT:VK_ACCESS_SHADER_WRITE_BIT;}
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,4,barriers.data());
  for(int j=0;j<3;j++){VkBufferImageCopy c{};c.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};c.imageExtent={images[j].w,images[j].h,1};vkCmdCopyBufferToImage(cmd,uploads[j].b,images[j].i,VK_IMAGE_LAYOUT_GENERAL,1,&c);barriers[j].oldLayout=VK_IMAGE_LAYOUT_GENERAL;barriers[j].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barriers[j].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;}
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,3,barriers.data());
  PC pc{10,1,.5f,.5f,.5f,0,s.flags,0,RW,RH,SCALE,0,1};static_assert(sizeof(PC)==52);
  vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&ds,0,nullptr);vkCmdPushConstants(cmd,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);vkCmdDispatch(cmd,(W+7)/8,(H+7)/8,1);
  auto barrier=barriers[3];barrier.oldLayout=VK_IMAGE_LAYOUT_GENERAL;barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
  VkBufferImageCopy read{};read.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};read.imageExtent={W,H,1};vkCmdCopyImageToBuffer(cmd,images[3].i,VK_IMAGE_LAYOUT_GENERAL,out.b,1,&read);VK_CHECK(vkEndCommandBuffer(cmd));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;VK_CHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));VK_CHECK(vkQueueWaitIdle(queue));
  std::vector<uint8_t> result(W*H*4);void* mapped;VK_CHECK(vkMapMemory(device,out.m,0,out.size,0,&mapped));memcpy(result.data(),mapped,result.size());vkUnmapMemory(device,out.m);
  vkFreeCommandBuffers(device,pool,1,&cmd);vkDestroyDescriptorPool(device,dp,nullptr);vkDestroyPipeline(device,pipeline,nullptr);vkDestroyShaderModule(device,sm,nullptr);vkDestroyPipelineLayout(device,pl,nullptr);vkDestroyDescriptorSetLayout(device,layout,nullptr);for(auto b:uploads)destroy(b);for(auto i:images)destroy(i);for(auto b:buffers)destroy(b);destroy(out);return result;
 }
};

uint32_t fbits(float f){uint32_t u;memcpy(&u,&f,4);return u;}
uint16_t hbits(float f){_Float16 h=f;uint16_t u;memcpy(&u,&h,2);return u;}
uint32_t motion_bits(float x,float y){return uint32_t(hbits(x/SCALE))|(uint32_t(hbits(y/SCALE))<<16);}
float shade(float x,float y,float cx){return std::clamp((58.f-std::abs(x-cx))/2.f,0.f,1.f)*std::clamp((22.f-std::abs(y-410.f))/2.f,0.f,1.f);}
float grain(float x,float y,int amp){int ix=int(std::floor(x)),iy=int(std::floor(y));return float(((ix*17+iy*23)%29+29)%29-14)*float(amp)/14.f;}
bool body(float x,float y,float cx){return std::abs(x-cx)<54 && y>295 && y<365;}
void mask_rect(Scene& s,int slot,int x0,int y0,int x1,int y1){for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++){uint32_t i=uint32_t(slot)*2u*MN+uint32_t(y)*120u+uint32_t(x/32);s.masks[i]|=1u<<uint32_t(x%32);}}
Scene scene(int kind){
 Scene s;s.a.resize(W*H);s.b.resize(W*H);s.expected.resize(W*H);int amp=kind==1?40:16;
 for(uint32_t y=0;y<H;y++)for(uint32_t x=0;x<W;x++){
  float px=x+.5f,py=y+.5f,a=(180+grain(px,py,amp))*(1-.65f*shade(px,py,250)),b=(180+grain(px+18,py-100,amp))*(1-.65f*shade(px,py,256));
  if(body(px,py,250))a=35;if(body(px,py,256))b=35;
  float alphaA=0,alphaB=0;
  if(kind>=3&&kind<=5&&x>=220&&x<290&&y>=392&&y<408){a=kind==4?145:241;b=kind==4?180:230;if(kind!=5){alphaA=kind==4?115:255;alphaB=kind==4?64:255;}}
  if(kind==6&&x>=218&&x<320&&y>=337&&y<362){a=245;alphaA=255;}
  s.a[y*W+x]={a/255,a/255,a/255,alphaA/255};s.b[y*W+x]={b/255,b/255,b/255,alphaB/255};
  s.expected[y*W+x]=uint8_t(std::lround((180+grain(px+9,py-50,amp))*(1-.65f*shade(px,py,253))));
 }
 s.lvl.resize(RW*RH);s.snap.resize(3ull*RN*2);s.keys.resize(RN,1);s.masks.resize(2000000);s.tags.fill(0);s.tags[1]=10;s.tags[0]=9;s.tags[17]=10;s.tags[16]=9;
 for(uint32_t y=0;y<RH;y++)for(uint32_t x=0;x<RW;x++){
  float px=(x+.5f)*SCALE,py=(y+.5f)*SCALE;bool a=body(px,py,250),b=body(px,py,256),mid=body(px,py,253);
  float za=a?5:10,zb=b?5:10,z=mid?5:10,amx=a?-6.f:18.f,bmx=b?-6.f:18.f,mx=mid?-6.f:18.f;
  float amy=a?0.f:-100.f,bmy=b?0.f:-100.f,my=mid?0.f:-100.f;
  if(kind==2){za=zb=z=10;amx=bmx=mx=18;amy=bmy=my=0;}
  if(kind==7&&py>380)z=2.5f;
  if(kind==9&&py>380){za=zb=z=30;}
  if(kind==14){amx=bmx=mx=amy=bmy=my=0;}
  s.lvl[y*RW+x]={hbits(mx/SCALE),hbits(my/SCALE),hbits(.05f/z),hbits(1)};
  uint32_t i=y*2560u+x;s.snap[2ull*i]=motion_bits(amx,amy);s.snap[2ull*i+1]=fbits(.05f/za);
  s.snap[2ull*(RN+i)]=motion_bits(bmx,bmy);s.snap[2ull*(RN+i)+1]=fbits(.05f/zb);
 }
 if(kind==3||kind==4)s.flags=1;
 if(kind==5){s.flags=512;mask_rect(s,0,220,392,290,408);mask_rect(s,1,220,392,290,408);}
 if(kind==6){s.flags=512;mask_rect(s,0,218,337,320,362);}
 if(kind==8)s.flags=2;
 if(kind==10)s.flags=8;
 if(kind==11)s.tags[1]=10|0x40000000u;
 if(kind==12)s.tags[0]=9|0x80000000u;
 if(kind==13)s.tags[0]=0;
 if(kind==14)s.b=s.a;
 return s;
}
int differences(const std::vector<uint8_t>& a,const std::vector<uint8_t>& b,int x0,int y0,int x1,int y1){int n=0;for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++)if(memcmp(&a[(y*W+x)*4],&b[(y*W+x)*4],4))n++;return n;}
double error(const std::vector<uint8_t>& a,const Scene& s){double e=0;int n=0;for(int y=392;y<408;y++)for(int x=220;x<290;x++){e+=std::abs(int(a[(y*W+x)*4])-int(s.expected[y*W+x]));n++;}return e/n;}
int main(int argc,char**argv){
 try{if(argc!=5)throw std::runtime_error("Usage: motion_test base.spv first-shadow-hold.spv candidate.spv control|ui");Context context;bool control=std::string(argv[4])=="control";bool passed=true;
  const char* names[]={"one_visible_shadow","textured_shadow_mean","both_visible_original_path","subtitle_alpha","subtitle_fade_alpha","subtitle_exact_mask","ui_source_rejected","foreground_arrival","hdr_original_path","distant_world_original_path","copy_mode","camera_cut","stale_menu","missing_previous_snapshot","still_scene"};
  for(int kind=0;kind<15;kind++){auto s=scene(kind);auto base=context.run(argv[1],s),first=context.run(argv[2],s),candidate=context.run(argv[3],s);
   if(kind<=1){double eb=error(base,s),ef=error(first,s),ec=error(candidate,s);bool ok=control?(candidate==first):(ec<eb);passed&=ok;std::cout<<"{\"case\":\""<<names[kind]<<"\",\"base_shadow_mae\":"<<eb<<",\"first_shadow_hold_mae\":"<<ef<<",\"candidate_shadow_mae\":"<<ec<<",\"pass\":"<<(ok?"true":"false")<<"}\n";}
   else{int x0=220,y0=392,x1=290,y1=408;if(kind==2){x0=32;y0=32;x1=W-32;y1=H-32;}if(kind==8||kind==10||kind==11||kind==12||kind==13||kind==14){x0=y0=0;x1=W;y1=H;}
    int diff=differences(base,candidate,x0,y0,x1,y1);bool required=kind==2||kind==3||kind==4||kind==5||kind==6||kind==7||kind==10||kind==11||kind==12||kind==14;bool ok=control?(candidate==first):(!required||diff==0);passed&=ok;std::cout<<"{\"case\":\""<<names[kind]<<"\",\"pixels_changed_from_C7B3\":"<<diff<<",\"required_C7B3_equality\":"<<((!control&&required)?"true":"false")<<",\"first_shadow_hold_pixels_changed\":"<<differences(base,first,x0,y0,x1,y1)<<",\"pass\":"<<(ok?"true":"false")<<"}\n";}
  }return passed?0:1;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
}
