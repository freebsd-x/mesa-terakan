#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
static VkDevice dev;
static VkShaderModule mod(char const*p){FILE*f=fopen(p,"rb");if(!f)exit(9);static uint32_t b[1<<18];size_t n=fread(b,1,sizeof b,f);fclose(f);VkShaderModuleCreateInfo c={VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,0,0,n,b};VkShaderModule m;if(vkCreateShaderModule(dev,&c,0,&m))exit(8);return m;}
int main(int c,char**v){
 VkApplicationInfo a={VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=VK_API_VERSION_1_0};VkInstanceCreateInfo ic={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&a};VkInstance i;if(vkCreateInstance(&ic,0,&i))return 7;
 uint32_t n=1;VkPhysicalDevice p;vkEnumeratePhysicalDevices(i,&n,&p);VkPhysicalDeviceFeatures f;vkGetPhysicalDeviceFeatures(p,&f);float q=1;VkDeviceQueueCreateInfo qc={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueCount=1,.pQueuePriorities=&q};
 VkDeviceCreateInfo dc={VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qc,.pEnabledFeatures=&f};if(vkCreateDevice(p,&dc,0,&dev))return 7;
 VkDescriptorSetLayoutBinding b[20];VkDescriptorType t[20]={7,7,1,1,1,1,1,1,1,1,1,1,3,3,6,4,5,10,8,1};
 int cs=!strcmp(v[1],"comp");
 for(int k=0;k<20;k++)b[k]=(VkDescriptorSetLayoutBinding){k,t[k],k==19?3:1,(cs?VK_SHADER_STAGE_COMPUTE_BIT:VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT)};
 if(cs)b[17].descriptorCount=0;
 VkDescriptorSetLayoutCreateInfo sc={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,.bindingCount=20,.pBindings=b};
 if(!cs){b[0].stageFlags=b[1].stageFlags=b[12].stageFlags=b[13].stageFlags=b[16].stageFlags=b[17].stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;}
 VkDescriptorSetLayout sl;if(vkCreateDescriptorSetLayout(dev,&sc,0,&sl))return 6;
 VkPushConstantRange pr={cs?VK_SHADER_STAGE_COMPUTE_BIT:VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,128};VkPipelineLayoutCreateInfo lc={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,.setLayoutCount=1,.pSetLayouts=&sl,.pushConstantRangeCount=1,.pPushConstantRanges=&pr};VkPipelineLayout l;if(vkCreatePipelineLayout(dev,&lc,0,&l))return 6;
 VkPipeline pipe=0;VkResult r;
 if(cs){VkComputePipelineCreateInfo cp={VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,0,0,VK_SHADER_STAGE_COMPUTE_BIT,mod(v[2]),"main"},.layout=l};r=vkCreateComputePipelines(dev,0,1,&cp,0,&pipe);}
 else{VkPipelineShaderStageCreateInfo st[2]={{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,0,0,VK_SHADER_STAGE_VERTEX_BIT,mod(v[2]),"main"},{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,0,0,VK_SHADER_STAGE_FRAGMENT_BIT,mod(v[3]),"main"}};
 VkAttachmentDescription at[1]={{0,37,1,2,0,2,1,0,1}};VkAttachmentReference rf={0,1};VkSubpassDescription sp={.colorAttachmentCount=1,.pColorAttachments=&rf};VkRenderPassCreateInfo rc={VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=1,.pAttachments=at,.subpassCount=1,.pSubpasses=&sp};VkRenderPass rp;if(vkCreateRenderPass(dev,&rc,0,&rp))return 5;
 VkPipelineVertexInputStateCreateInfo vi={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};VkPipelineInputAssemblyStateCreateInfo ia={VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,.topology=3};VkViewport vp={0,0,8,8,0,1};VkRect2D s={{0,0},{8,8}};VkPipelineViewportStateCreateInfo vs={VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,0,0,1,&vp,1,&s};VkPipelineRasterizationStateCreateInfo rs={VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,.lineWidth=1};VkPipelineMultisampleStateCreateInfo ms={VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,.rasterizationSamples=1};VkPipelineColorBlendAttachmentState ba={.colorWriteMask=15};VkPipelineColorBlendStateCreateInfo cb={VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,.attachmentCount=1,.pAttachments=&ba};
 VkGraphicsPipelineCreateInfo g={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.stageCount=2,.pStages=st,.pVertexInputState=&vi,.pInputAssemblyState=&ia,.pViewportState=&vs,.pRasterizationState=&rs,.pMultisampleState=&ms,.pColorBlendState=&cb,.layout=l,.renderPass=rp};r=vkCreateGraphicsPipelines(dev,0,1,&g,0,&pipe);}
 printf("RESULT %d\n",r);return r!=0;}
