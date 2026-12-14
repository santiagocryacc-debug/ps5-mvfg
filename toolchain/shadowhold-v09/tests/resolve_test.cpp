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
constexpr uint32_t W=256,H=192,MW=1280,MH=720;
using V4=std::array<float,4>;
struct Buffer { VkBuffer b{}; VkDeviceMemory m{}; VkDeviceSize size{}; };
struct Image { VkImage i{}; VkDeviceMemory m{}; VkImageView v{}; uint32_t w,h; VkFormat format; };
struct PC { uint32_t flags,level,num_levels,dir; float t; uint32_t w,h,seq; };
struct Scene { std::vector<V4> a,b,gv,da,db; std::vector<uint8_t> expected; uint32_t flags=256; };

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
  const std::array<const std::vector<V4>*,6> input{&s.a,&s.b,&s.a,&s.gv,&s.da,&s.db};
  std::array<Image,7> images;std::array<Buffer,6> uploads;
  for(int j=0;j<6;j++){bool full=j<3;images[j]=image(full?W:MW,full?H:MH,VK_FORMAT_R32G32B32A32_SFLOAT,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT);uploads[j]=buffer(input[j]->size()*sizeof(V4),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,input[j]->data());}
  images[6]=image(W,H,VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  std::array<uint32_t,256> tag{};tag[13]=10;tag[12]=9;auto tags=buffer(sizeof(tag),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,tag.data());
  std::vector<uint32_t> mask(4096);auto masks=buffer(mask.size()*4,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,mask.data());auto out=buffer(W*H*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
  std::array<VkDescriptorSetLayoutBinding,9> binding{};
  for(uint32_t j=0;j<9;j++){binding[j].binding=j;binding[j].descriptorCount=1;binding[j].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;binding[j].descriptorType=j<3?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:j<6?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:j==7?VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;}
  VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};lc.bindingCount=9;lc.pBindings=binding.data();VkDescriptorSetLayout layout;VK_CHECK(vkCreateDescriptorSetLayout(device,&lc,nullptr,&layout));
  VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(PC)};VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&layout;plc.pushConstantRangeCount=1;plc.pPushConstantRanges=&range;VkPipelineLayout pl;VK_CHECK(vkCreatePipelineLayout(device,&plc,nullptr,&pl));
  std::ifstream file(spv,std::ios::binary|std::ios::ate);if(!file)throw std::runtime_error("Cannot read "+spv);size_t bytes=file.tellg();file.seekg(0);std::vector<uint32_t> words(bytes/4);file.read((char*)words.data(),bytes);
  VkShaderModuleCreateInfo smc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};smc.codeSize=bytes;smc.pCode=words.data();VkShaderModule sm;VK_CHECK(vkCreateShaderModule(device,&smc,nullptr,&sm));
  VkComputePipelineCreateInfo pic{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};pic.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};pic.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pic.stage.module=sm;pic.stage.pName="main";pic.layout=pl;VkPipeline pipeline;VK_CHECK(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pic,nullptr,&pipeline));
  std::array<VkDescriptorPoolSize,4> poolSize{{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,3},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,3},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}}};
  VkDescriptorPoolCreateInfo dpc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};dpc.maxSets=1;dpc.poolSizeCount=4;dpc.pPoolSizes=poolSize.data();VkDescriptorPool dp;VK_CHECK(vkCreateDescriptorPool(device,&dpc,nullptr,&dp));VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};dai.descriptorPool=dp;dai.descriptorSetCount=1;dai.pSetLayouts=&layout;VkDescriptorSet ds;VK_CHECK(vkAllocateDescriptorSets(device,&dai,&ds));
  std::array<VkDescriptorImageInfo,7> ii{};for(int j=0;j<7;j++){ii[j].sampler=j<3?sampler:VK_NULL_HANDLE;ii[j].imageView=images[j].v;ii[j].imageLayout=VK_IMAGE_LAYOUT_GENERAL;}
  std::array<VkDescriptorBufferInfo,2> bi{{{tags.b,0,tags.size},{masks.b,0,masks.size}}};std::array<VkWriteDescriptorSet,9> writes{};
  for(uint32_t j=0;j<9;j++){auto& w=writes[j];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=ds;w.dstBinding=j;w.descriptorCount=1;w.descriptorType=binding[j].descriptorType;if(j<6)w.pImageInfo=&ii[j];else if(j==7)w.pImageInfo=&ii[6];else w.pBufferInfo=&bi[j==6?0:1];}
  vkUpdateDescriptorSets(device,9,writes.data(),0,nullptr);
  VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};cai.commandPool=pool;cai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cai.commandBufferCount=1;VkCommandBuffer cmd;VK_CHECK(vkAllocateCommandBuffers(device,&cai,&cmd));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};VK_CHECK(vkBeginCommandBuffer(cmd,&begin));
  std::array<VkImageMemoryBarrier,7> barriers{};for(int j=0;j<7;j++){auto& b=barriers[j];b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;b.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;b.newLayout=VK_IMAGE_LAYOUT_GENERAL;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=images[j].i;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};b.dstAccessMask=j<6?VK_ACCESS_TRANSFER_WRITE_BIT:VK_ACCESS_SHADER_WRITE_BIT;}
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,7,barriers.data());
  for(int j=0;j<6;j++){VkBufferImageCopy c{};c.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};c.imageExtent={images[j].w,images[j].h,1};vkCmdCopyBufferToImage(cmd,uploads[j].b,images[j].i,VK_IMAGE_LAYOUT_GENERAL,1,&c);barriers[j].oldLayout=VK_IMAGE_LAYOUT_GENERAL;barriers[j].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barriers[j].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;}
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,6,barriers.data());
  PC pc{s.flags,0,1,0,0.5f,W,H,10};vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&ds,0,nullptr);vkCmdPushConstants(cmd,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);vkCmdDispatch(cmd,(W+7)/8,(H+7)/8,1);
  auto barrier=barriers[6];barrier.oldLayout=VK_IMAGE_LAYOUT_GENERAL;barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
  VkBufferImageCopy read{};read.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};read.imageExtent={W,H,1};vkCmdCopyImageToBuffer(cmd,images[6].i,VK_IMAGE_LAYOUT_GENERAL,out.b,1,&read);VK_CHECK(vkEndCommandBuffer(cmd));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;VK_CHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));VK_CHECK(vkQueueWaitIdle(queue));
  std::vector<uint8_t> result(W*H*4);void* mapped;VK_CHECK(vkMapMemory(device,out.m,0,out.size,0,&mapped));memcpy(result.data(),mapped,result.size());vkUnmapMemory(device,out.m);
  vkFreeCommandBuffers(device,pool,1,&cmd);vkDestroyDescriptorPool(device,dp,nullptr);vkDestroyPipeline(device,pipeline,nullptr);vkDestroyShaderModule(device,sm,nullptr);vkDestroyPipelineLayout(device,pl,nullptr);vkDestroyDescriptorSetLayout(device,layout,nullptr);for(auto b:uploads)destroy(b);for(auto i:images)destroy(i);destroy(tags);destroy(masks);destroy(out);return result;
 }
};

float near_depth(float z){return 17.f-std::log2(1.f+z);}
float shadow(float x,float y,float cx){float edge=std::clamp((37.f-std::abs(x-cx))/2.f,0.f,1.f);float vertical=std::clamp((13.f-std::abs(y-165.f))/2.f,0.f,1.f);return edge*vertical;}
Scene scene(int kind){
 Scene s;s.a.resize(W*H);s.b.resize(W*H);s.expected.resize(W*H);
 auto body=[&](float x,float y,float cx){float half=kind==1?6.f:32.f;return std::abs(x-cx)<half&&y>105&&y<141;};
 for(uint32_t y=0;y<H;y++)for(uint32_t x=0;x<W;x++){
  float px=x+.5f,py=y+.5f;
  float a=180.f*(1.f-.65f*shadow(px,py,122.f)),b=180.f*(1.f-.65f*shadow(px,py,128.f));
  if(kind==1){a=float(40+(x*41+y*17)%180);b=float(40+((x+18)*41+y*17)%180);}
  if(body(px,py,122))a=kind==7?30.f+3.f*(px-122.f+32.f):35.f;
  if(body(px,py,128))b=kind==7?30.f+3.f*(px-128.f+32.f):35.f;
  if(kind==1&&py>92&&py<120&&std::abs(px-128)<12){a=(x%3)?20:250;b=(x%4)?20:250;}
  s.a[y*W+x]={a/255,a/255,a/255,1};s.b[y*W+x]={b/255,b/255,b/255,1};
  s.expected[y*W+x]=uint8_t(std::lround(180.f*(1.f-.65f*shadow(px,py,125.f))));
 }
 s.gv.resize(MW*MH);s.da.resize(MW*MH);s.db.resize(MW*MH);
 for(uint32_t y=0;y<MH;y++)for(uint32_t x=0;x<MW;x++){
  float px=(x+.5f)*3.f,py=(y+.5f)*3.f;bool a=body(px,py,122),b=body(px,py,128),mid=body(px,py,125);
  float az=a?5:10,bz=b?5:10,gz=mid?5:10;
  float af=az,bf=bz;
  if(kind==1&&py>90&&py<124&&std::abs(px-128)<14){az=bz=gz=5;af=bf=70;}
  if(kind==2&&py>150){az=bz=gz=af=bf=3;}
  if(kind==7&&py>123){if(a)az=af=6;if(b)bz=bf=6;if(mid)gz=6;}
  s.da[y*MW+x]={a?-6.f:18.f,!a&&kind==6?-48.f:0.f,near_depth(az),near_depth(af)};
  s.db[y*MW+x]={b?-6.f:18.f,!b&&kind==6?-48.f:0.f,near_depth(bz),near_depth(bf)};
  s.gv[y*MW+x]={mid&&!(kind==7&&py>123)?-6.f:18.f,!mid&&kind==6?-48.f:0.f,near_depth(gz),kind==3&&!mid?1.f:2.f};
 }
 if(kind==4){s.b=s.a;for(auto* a:{&s.gv,&s.da,&s.db})for(auto& d:*a)d[0]=d[1]=0;}
 if(kind==5)s.flags|=128;
 return s;
}
int differences(const std::vector<uint8_t>& a,const std::vector<uint8_t>& b,int x0,int y0,int x1,int y1){int n=0;for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++)if(std::memcmp(&a[(y*W+x)*4],&b[(y*W+x)*4],3))n++;return n;}
double error(const std::vector<uint8_t>& a,const Scene& s,int y1=183){double e=0;int n=0;for(int y=150;y<y1;y++)for(int x=65;x<190;x++){e+=std::abs(int(a[(y*W+x)*4])-int(s.expected[y*W+x]));n++;}return e/n;}
int main(int argc,char**argv){
 try{if(argc!=4)throw std::runtime_error("Usage: resolve_test base.spv current.spv candidate.spv");Context context;bool passed=true;
  for(int kind=0;kind<8;kind++){Scene s=scene(kind);auto base=context.run(argv[1],s),current=context.run(argv[2],s),candidate=context.run(argv[3],s);int diff;
   if(kind==0||kind==6){double oldError=error(current,s,kind==6?168:183),newError=error(candidate,s,kind==6?168:183);diff=differences(base,candidate,94,107,156,139);bool ok=newError<oldError&&diff==0;passed&=ok;std::cout<<"{\"case\":\""<<(kind==6?"one_warp_occluded_shadow":"moving_shadow_and_car_edges")<<"\",\"current_shadow_mae\":"<<oldError<<",\"candidate_shadow_mae\":"<<newError<<",\"car_body_pixels_changed_from_base\":"<<diff<<",\"pass\":"<<(ok?"true":"false")<<"}\n";}
   else if(kind==7){diff=differences(base,candidate,105,127,150,139);bool ok=diff==0;passed&=ok;std::cout<<"{\"case\":\"car_surface_with_background_projected_motion\",\"pixels_changed_from_base\":"<<diff<<",\"current_pixels_changed_from_base\":"<<differences(base,current,105,127,150,139)<<",\"pass\":"<<(ok?"true":"false")<<"}\n";}
   else {const char* names[]={"unused","thin_character_hair","foreground_in_front_of_anchor","recovered_road","still_frame","hdr_unchanged"};int y0=kind==2||kind==3?150:0,x0=kind==2||kind==3?32:0;const auto& reference=kind==5?current:base;diff=differences(reference,candidate,x0,y0,kind==2||kind==3?220:W,H);bool ok=diff==0;passed&=ok;std::cout<<"{\"case\":\""<<names[kind]<<"\",\"pixels_changed_from_reference\":"<<diff<<",\"current_pixels_changed_from_base\":"<<differences(base,current,x0,y0,kind==2||kind==3?220:W,H)<<",\"pass\":"<<(ok?"true":"false")<<"}\n";}
  }return passed?0:1;
 }catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 2;}
}
