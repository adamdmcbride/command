// Exercise the actual Vulkan queue via the loader, including replay and fence reuse.
#include <vulkan/vulkan.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static void check(VkResult result) {
	if (result != VK_SUCCESS) {
		std::fprintf(stderr, "Vulkan error %d\n", result);
		std::exit(1);
	}
}

int main() {
	VkApplicationInfo app{};
	app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	app.apiVersion = VK_API_VERSION_1_2;
	VkInstanceCreateInfo info{};
	info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	info.pApplicationInfo = &app;
	VkInstance instance;
	check(vkCreateInstance(&info, nullptr, &instance));
	uint32_t count = 1;
	VkPhysicalDevice gpu;
	check(vkEnumeratePhysicalDevices(instance, &count, &gpu));
	if (count != 1) return 1;
	VkPhysicalDeviceProperties properties;
	vkGetPhysicalDeviceProperties(gpu, &properties);
	std::printf("Testing %s\n", properties.deviceName);

	const float priority = 1;
	VkDeviceQueueCreateInfo q{};
	q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
	q.queueCount = 1;
	q.pQueuePriorities = &priority;
	VkDeviceCreateInfo device_info{};
	device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	device_info.queueCreateInfoCount = 1;
	device_info.pQueueCreateInfos = &q;
	VkDevice device;
	check(vkCreateDevice(gpu, &device_info, nullptr, &device));
	VkQueue queue;
	vkGetDeviceQueue(device, 0, 0, &queue);

	constexpr unsigned slots = 38, words = 1024, bytes = words * sizeof(uint32_t);
	VkBufferCreateInfo buffer_info{};
	buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	buffer_info.size = slots * bytes;
	buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	VkBuffer buffer;
	check(vkCreateBuffer(device, &buffer_info, nullptr, &buffer));
	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(device, buffer, &requirements);
	VkPhysicalDeviceMemoryProperties memory;
	vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
	constexpr auto flags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
	VkMemoryAllocateInfo alloc{};
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = requirements.size;
	while (alloc.memoryTypeIndex < memory.memoryTypeCount) {
		const auto i = alloc.memoryTypeIndex;
		if ((requirements.memoryTypeBits & (1u << i)) &&
				(memory.memoryTypes[i].propertyFlags & flags) == flags) break;
		++alloc.memoryTypeIndex;
	}
	if (alloc.memoryTypeIndex == memory.memoryTypeCount) return 1;
	VkDeviceMemory backing;
	check(vkAllocateMemory(device, &alloc, nullptr, &backing));
	check(vkBindBufferMemory(device, buffer, backing, 0));
	void *mapped;
	check(vkMapMemory(device, backing, 0, alloc.allocationSize, 0, &mapped));
	auto data = static_cast<uint32_t *>(mapped);

	VkCommandPoolCreateInfo pci{};
	pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	VkCommandPool pool;
	check(vkCreateCommandPool(device, &pci, nullptr, &pool));
	VkCommandBufferAllocateInfo ai{};
	ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	ai.commandPool = pool;
	ai.commandBufferCount = 1;
	VkFenceCreateInfo fi{};
	fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	VkFence fence;
	check(vkCreateFence(device, &fi, nullptr, &fence));
	VkSemaphoreCreateInfo si{};
	si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
	VkSemaphore ready;
	check(vkCreateSemaphore(device, &si, nullptr, &ready));

	for (unsigned length : {1u, 4u, 15u, 16u, 17u, 33u}) {
		std::array<uint32_t, slots * words> expected{};
		for (unsigned i = 0; i < words; ++i) {
			expected[i] = length ^ (0x9e3779b9u * i);
			expected[3 * words + i] = ~expected[i];
		}
		std::memcpy(data, expected.data(), buffer_info.size);
		auto record = [&](unsigned from, unsigned to) {
			VkCommandBuffer cmd;
			check(vkAllocateCommandBuffers(device, &ai, &cmd));
			VkCommandBufferBeginInfo begin{};
			begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
			begin.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
			check(vkBeginCommandBuffer(cmd, &begin));
			VkMemoryBarrier dep{};
			dep.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
			dep.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
					0, 1, &dep, 0, nullptr, 0, nullptr);
			if (from != to) {
				VkBufferCopy region{from * bytes, to * bytes, bytes};
				vkCmdCopyBuffer(cmd, buffer, buffer, 1, &region);
			}
			if (to == slots - 1) {
				dep.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
				vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
						0, 1, &dep, 0, nullptr, 0, nullptr);
			}
			check(vkEndCommandBuffer(cmd));
			return cmd;
		};
		// Copy twice from the same source after replacing its contents. The
		// replay must not reuse the first Metal command buffer or its result.
		auto repeated = record(0, 1);
		std::vector<VkCommandBuffer> work{repeated, record(1, 2), record(3, 0), repeated, record(0, 0)};
		std::memcpy(expected.data() + 2 * words, expected.data(), bytes);
		for (auto slot : {0, 1})
			std::memcpy(expected.data() + slot * words, expected.data() + 3 * words, bytes);
		unsigned last = 1;
		for (unsigned i = 0; i < length; ++i) {
			work.push_back(record(last, 4 + i));
			last = 4 + i;
			std::memcpy(expected.data() + last * words, expected.data(), bytes);
		}
		VkCommandBuffer consumer = record(last, slots - 1);
		std::memcpy(expected.data() + (slots - 1) * words, expected.data(), bytes);
		VkPipelineStageFlags wait = VK_PIPELINE_STAGE_TRANSFER_BIT;
		VkSubmitInfo submit[2]{};
		submit[0].sType = submit[1].sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
		submit[0].commandBufferCount = uint32_t(work.size());
		submit[0].pCommandBuffers = work.data();
		submit[0].signalSemaphoreCount = 1;
		submit[0].pSignalSemaphores = &ready;
		submit[1].waitSemaphoreCount = 1;
		submit[1].pWaitSemaphores = &ready;
		submit[1].pWaitDstStageMask = &wait;
		submit[1].commandBufferCount = 1;
		submit[1].pCommandBuffers = &consumer;
		check(vkQueueSubmit(queue, 2, submit, fence));
		check(vkWaitForFences(device, 1, &fence, VK_TRUE, 5000000000ull));
		if (std::memcmp(data, expected.data(), buffer_info.size)) {
			std::fprintf(stderr, "Transfer mismatch for length %u\n", length);
			return 1;
		}
		check(vkResetFences(device, 1, &fence));
		check(vkResetCommandPool(device, pool, 0));
	}
	check(vkDeviceWaitIdle(device));
	vkDestroySemaphore(device, ready, nullptr);
	vkDestroyFence(device, fence, nullptr);
	vkDestroyCommandPool(device, pool, nullptr);
	vkUnmapMemory(device, backing);
	vkDestroyBuffer(device, buffer, nullptr);
	vkFreeMemory(device, backing, nullptr);
	vkDestroyDevice(device, nullptr);
	vkDestroyInstance(instance, nullptr);
	std::puts("MESA_SUBMIT_PASS");
}
