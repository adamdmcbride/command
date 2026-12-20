// Companion for the monolithic binary draw. No queue or presentation.
#define FN(name) load<PFN_vk##name>(t, "vk" #name)
struct Scene {
    const vkt &t;
    VkDevice d;
    VkImage image[3]{};
    VkImageView view[3]{};
    VkDeviceMemory mem[4]{};
    VkImageMemoryBarrier barriers[3]{};
    VkRenderPass pass[2]{};
    VkFramebuffer frame[2]{};
    VkBuffer buffer{};
    const VkFormat color = VK_FORMAT_R8G8B8A8_UNORM, depth = VK_FORMAT_D16_UNORM;
    void allocate(VkMemoryRequirements req, unsigned i) {
        VkPhysicalDeviceMemoryProperties props{};
        FN(GetPhysicalDeviceMemoryProperties)(t.pd, &props);
        auto ai = init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = req.size;
        const unsigned wanted = i==3 ?
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : 0;
        for (unsigned k=0; k<props.memoryTypeCount;++k) {
            if (!(req.memoryTypeBits & (1u<<k)) ||
                (props.memoryTypes[k].propertyFlags & wanted) != wanted) continue;
            ai.memoryTypeIndex = k;
            VK(FN(AllocateMemory)(d,&ai,nullptr,&mem[i]));
            return;
        }
        require(false,"memory type");
    }
    void target(unsigned i) {
        auto info = init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = i == 2 ? depth : color;
        info.extent = {32,32,1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = i==2 ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT :
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VK(FN(CreateImage)(d,&info,nullptr,&image[i]));
        VkMemoryRequirements req{};
        FN(GetImageMemoryRequirements)(d,image[i],&req);
        allocate(req,i);
        VK(FN(BindImageMemory)(d,image[i],mem[i],0));
        auto v = init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        v.image = image[i];
        v.viewType = VK_IMAGE_VIEW_TYPE_2D;
        v.format = info.format;
        v.subresourceRange = {i==2 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VK(FN(CreateImageView)(d,&v,nullptr,&view[i]));
        auto &b = barriers[i];
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image[i];
        b.subresourceRange = v.subresourceRange;
        b.newLayout = i==2 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL :
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.dstAccessMask = i==2 ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT :
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    }
    void framebuffer(unsigned i) {
        VkAttachmentDescription a[2]{};
        VkAttachmentReference refs[2]{};
        for(unsigned j=0;j<2;++j) {
            a[j].format = j ? depth : color;
            a[j].samples = VK_SAMPLE_COUNT_1_BIT;
            a[j].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            a[j].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            a[j].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            a[j].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            a[j].finalLayout = barriers[j?2:i].newLayout;
            a[j].initialLayout = (i && !j) ? VK_IMAGE_LAYOUT_UNDEFINED : a[j].finalLayout;
            refs[j] = {j,a[j].finalLayout};
        }
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = refs;
        sub.pDepthStencilAttachment = &refs[1];
        auto rp = init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        rp.attachmentCount=2;
        rp.pAttachments=a;
        rp.subpassCount=1;
        rp.pSubpasses=&sub;
        VK(FN(CreateRenderPass)(d,&rp,nullptr,&pass[i]));
        VkImageView views[]={view[i],view[2]};
        auto fb = init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
        fb.renderPass=pass[i];
        fb.attachmentCount=2;
        fb.pAttachments=views;
        fb.width=fb.height=32;
        fb.layers=1;
        VK(FN(CreateFramebuffer)(d,&fb,nullptr,&frame[i]));
    }
    void vertices() {
        auto b = init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        b.size = 1024; b.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        VK(FN(CreateBuffer)(d,&b,nullptr,&buffer));
        VkMemoryRequirements req{};
        FN(GetBufferMemoryRequirements)(d,buffer,&req);
        allocate(req,3);
        VK(FN(BindBufferMemory)(d,buffer,mem[3],0));
        void *map=nullptr;
        VK(FN(MapMemory)(d,mem[3],0,1024,0,&map));
        float *values = static_cast<float *>(map);
        constexpr float origin[4][2]={{-.25f,-.25f},{-1,-.25f},{-1,-1},{-.25f,-1}};
        for (unsigned k=0;k<4;++k) for (unsigned v:{0u,1u,2u,1u,2u,3u}) {
            *values++ = origin[k][0] + 1.25f * (v&1u);
            *values++ = origin[k][1] + 1.25f * (v>>1);
            *values++ = 0; *values++ = 1;
            *values++ = k==0 || k==3; *values++ = k==1; *values++ = k>=2; *values++ = 1;
        }
        require(values-static_cast<float *>(map)==192,"24 vertices");
        FN(UnmapMemory)(d,mem[3]);
    }
    explicit Scene(const vkt &ctx) : t(ctx), d(ctx.dev) {
        vertices();
        for(unsigned i=0;i<3;++i) target(i);
        for(unsigned i=0;i<2;++i) framebuffer(i);
    }
    void record(VkPipeline first, VkPipeline second) {
        auto pc = init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        VkCommandPool pool{};
        VK(FN(CreateCommandPool)(d,&pc,nullptr,&pool));
        auto a = init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        a.commandPool=pool; a.commandBufferCount=1; a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        VkCommandBuffer cmd{};
        VK(FN(AllocateCommandBuffers)(d,&a,&cmd));
        auto bi = init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        VK(FN(BeginCommandBuffer)(cmd,&bi));
        FN(CmdPipelineBarrier)(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, 0,0,nullptr,0,nullptr,3,barriers);
        for (unsigned i=0;i<2;++i) {
            auto rp = init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
            VkClearValue clear[2]{};
            clear[1].depthStencil.depth = 1;
            rp.renderPass=pass[i]; rp.framebuffer=frame[i]; rp.renderArea.extent={32,32};
            rp.clearValueCount=2; rp.pClearValues=clear;
            FN(CmdBeginRenderPass)(cmd,&rp,VK_SUBPASS_CONTENTS_INLINE);
            FN(CmdBindPipeline)(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,i ? second : first);
            VkDeviceSize zero=0;
            FN(CmdBindVertexBuffers)(cmd,0,1,&buffer,&zero);
            fprintf(stderr,"SCENE index=%u vertices=24\n",i);
            FN(CmdDraw)(cmd,24,1,0,0);
            FN(CmdEndRenderPass)(cmd);
        }
        VK(FN(EndCommandBuffer)(cmd));
        fprintf(stderr,"ENDED\n");
        FN(DestroyCommandPool)(d,pool,nullptr);
    }
    ~Scene() {
        for(unsigned i=0;i<2;++i) {
            FN(DestroyFramebuffer)(d,frame[i],nullptr);
            FN(DestroyRenderPass)(d,pass[i],nullptr);
        }
        for(unsigned i=0;i<3;++i) {
            FN(DestroyImageView)(d,view[i],nullptr);
            FN(DestroyImage)(d,image[i],nullptr);
        }
        FN(DestroyBuffer)(d,buffer,nullptr);
        for(auto m:mem) FN(FreeMemory)(d,m,nullptr);
    }
};
#undef FN
