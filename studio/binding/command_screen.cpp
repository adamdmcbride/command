// What perhaps is wrong with the text on the screen: off it, cut off, over other text, too small, or hardly to be seen. In words, as a
// game is tried out without a picture too. What moves, or has not stayed for a while, is not told of.
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>

#include <algorithm>
#include <map>
#include <vector>

using namespace godot;

namespace {

struct Drawn {
	Control *control;
	int layer;
	float clear; // 0: not seen at all
	Rect2 box; // where it is, or where its text is
	bool text;
	bool covered = false;
};

float font_size(Control *control) {
	const Ref<Resource> own = control->get("label_settings");
	return own.is_valid() ? float(own->get("font_size")) : control->get_theme_font_size(control->is_class("RichTextLabel") ? "normal_font_size" : "font_size");
}

void gather(Node *node, int layer, float clear, std::vector<Drawn> &out) {
	if (Object::cast_to<Viewport>(node) && node != node->get_tree()->get_root()) {
		return; // a picture of its own
	}
	if (const CanvasLayer *one = Object::cast_to<CanvasLayer>(node)) {
		if (!one->is_visible()) {
			return;
		}
		layer = one->get_layer();
		clear = 1;
	}
	if (const CanvasItem *item = Object::cast_to<CanvasItem>(node)) {
		if (!item->is_visible()) {
			return;
		}
		clear *= item->get_modulate().a;
	}
	Control *control = Object::cast_to<Control>(node);
	if (control && clear > 0.1f) {
		const bool words = control->is_class("Label") || control->is_class("RichTextLabel") || control->is_class("Button");
		const String says = words ? String(control->get("text")).strip_edges() : String();
		const Rect2 all(Vector2(), control->get_size());
		Rect2 box = all;
		if (Label *label = Object::cast_to<Label>(control)) {
			const bool wraps = int(label->get("autowrap_mode")) != 0;
			box.size = Vector2(wraps || bool(label->get("clip_text")) ? all.size.x : MIN(all.size.x, label->get_combined_minimum_size().x), MIN(all.size.y, float(label->get_line_count()) * label->get_line_height()));
			const int across = label->get_horizontal_alignment(), down = label->get_vertical_alignment();
			box.position = Vector2(across == 1 ? 0.5f : across == 2 ? 1 : 0, down == 1 ? 0.5f : down == 2 ? 1 : 0) * (all.size - box.size);
		} else if (control->is_class("RichTextLabel")) {
			box.size = Vector2(MIN(all.size.x, float(control->call("get_content_width"))), MIN(all.size.y, float(control->call("get_content_height"))));
		}
		const bool solid = (control->is_class("ColorRect") && Color(control->get("color")).a * clear > 0.4f) || control->is_class("Panel") || control->is_class("PanelContainer") || control->is_class("TextureRect");
		if (!says.is_empty() || solid) {
			out.push_back({ control, layer, clear, control->get_global_transform_with_canvas().xform(box), !says.is_empty() });
		}
	}
	for (int i = 0; i < node->get_child_count(true); i++) {
		gather(node->get_child(i, true), layer, clear, out);
	}
}

// Its words, and its path unless the engine made that up.
String called(Control *control) {
	String says = String(control->get("text")).strip_edges().replace("\n", " ");
	says = "\"" + (says.length() > 30 ? says.left(27) + "..." : says) + "\"";
	return String(control->get_name()).begins_with("@") ? says : says + " (" + control->get_name() + ")";
}

float light(const Color &color) {
	const Color c = color.srgb_to_linear();
	return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

// How much of the lighter one's light there is to the darker's (as WCAG has it).
float contrast(float a, float b) {
	return (MAX(a, b) + 0.05f) / (MIN(a, b) + 0.05f);
}

} // namespace

// The last look: what was wrong with which, and where that was.
static std::map<std::pair<uint64_t, int>, Rect2> last;

// `still`: only what was so at the last look too, and has not moved. `picture`: of the window, if there is one.
std::vector<std::pair<uint64_t, String>> command_screen(SceneTree *tree, bool still, const Ref<Image> &picture) {
	std::vector<std::pair<uint64_t, String>> said;
	std::map<std::pair<uint64_t, int>, Rect2> now;
	const Rect2 screen = tree->get_root()->get_visible_rect();
	std::vector<Drawn> all;
	gather(tree->get_root(), 0, 1, all);
	std::stable_sort(all.begin(), all.end(), [](const Drawn &a, const Drawn &b) { return a.layer < b.layer; });
	const auto tell = [&](const Drawn &one, int kind, const String &what) {
		const std::pair<uint64_t, int> key{ one.control->get_instance_id(), kind };
		now[key] = one.box;
		const auto was = last.find(key);
		if (!still || (was != last.end() && was->second.is_equal_approx(one.box))) {
			said.push_back({ key.first * 8 + kind, called(one.control) + " " + what });
		}
	};
	for (size_t i = 0; i < all.size(); i++) {
		for (size_t k = i + 1; all[i].text && k < all.size(); k++) {
			all[i].covered |= !all[k].text && all[k].box.has_point(all[i].box.get_center());
		}
	}
	for (size_t i = 0; i < all.size(); i++) {
		const Drawn &one = all[i];
		if (!one.text || one.covered || !one.box.has_area()) {
			continue;
		}
		// what it is shown in
		bool scrolls = false;
		Control *cut = nullptr;
		for (Node *up = one.control->get_parent(); up && Object::cast_to<CanvasItem>(up); up = up->get_parent()) {
			Control *in = Object::cast_to<Control>(up);
			scrolls |= up->is_class("ScrollContainer");
			if (in && in->is_clipping_contents() && !in->get_global_transform_with_canvas().xform(Rect2(Vector2(), in->get_size())).grow(3).encloses(one.box)) {
				cut = in;
			}
		}
		if (scrolls) {
			continue;
		}
		const float left = -one.box.position.x, top = -one.box.position.y, right = one.box.get_end().x - screen.size.x, bottom = one.box.get_end().y - screen.size.y;
		const float off = MAX(MAX(left, right), MAX(top, bottom));
		if (off > 3) {
			const char *side = off == left ? "left" : off == right ? "right" : off == top ? "top" : "bottom";
			tell(one, 0, vformat("is off the screen's %s by %d", side, int(off)));
			continue;
		}
		Label *label = Object::cast_to<Label>(one.control);
		if (cut) {
			tell(one, 1, "is cut off by " + String(cut->get_name()));
		} else if (label && (bool(label->get("clip_text")) || int(label->get("text_overrun_behavior")) != 0 || label->get_visible_line_count() < label->get_line_count())) {
			const Ref<Font> font = label->get_theme_font("font");
			if (label->get_visible_line_count() < label->get_line_count() || (int(label->get("autowrap_mode")) == 0 && font.is_valid() && float(Vector2(font->call("get_string_size", label->get_text(), 0, -1, int(font_size(label)))).x) > label->get_size().x + 2)) {
				tell(one, 1, "is cut off: its box is too small");
			}
		} else if (one.control->is_class("RichTextLabel") && !bool(one.control->get("scroll_active")) && float(one.control->call("get_content_height")) > one.control->get_size().y + 3) {
			tell(one, 1, "is cut off: its box is too small");
		}
		const float high = font_size(one.control) * one.control->get_global_transform_with_canvas().get_scale().y * tree->get_root()->get_final_transform().get_scale().y;
		if (high < 9) {
			tell(one, 2, vformat("is too small to read (%d pixels)", int(high)));
		}
		for (size_t k = 0; k < i; k++) {
			const Drawn &other = all[k];
			if (!other.text || other.covered || one.control->is_ancestor_of(other.control) || other.control->is_ancestor_of(one.control) || one.control->get("text") == other.control->get("text")) {
				continue;
			}
			const Rect2 both = one.box.intersection(other.box);
			if (both.size.x > 6 && both.size.y > 6 && both.get_area() > 0.2f * MIN(one.box.get_area(), other.box.get_area())) {
				tell(one, 3, "is over " + called(other.control));
				break;
			}
		}
		// against most of what is there, which is what is behind it
		if (picture.is_valid() && !one.control->is_class("Button") && one.clear > 0.5f) {
			const Ref<Resource> own = one.control->get("label_settings");
			const bool rich = one.control->is_class("RichTextLabel");
			const Color color = own.is_valid() ? Color(own->get("font_color")) : one.control->get_theme_color(rich ? "default_color" : "font_color");
			const bool edged = own.is_valid() ? int(own->get("outline_size")) > 0 || Color(own->get("shadow_color")).a > 0.3f && int(own->get("shadow_size")) > 0
											  : one.control->get_theme_constant("outline_size") > 0 || one.control->get_theme_color("font_shadow_color").a > 0.3f;
			const Rect2 on = tree->get_root()->get_final_transform().xform(one.box);
			const Vector2 pixels = Vector2(picture->get_size()) / Vector2(tree->get_root()->get_size());
			std::vector<float> lights;
			for (int s = 0; s < 400 && !rich && !edged; s++) {
				const Vector2i at = (on.position + on.size * Vector2((s % 40 + 0.5f) / 40, (s / 40 + 0.5f) / 10)) * pixels;
				if (Rect2i(Vector2i(), picture->get_size()).has_point(at)) {
					lights.push_back(light(picture->get_pixelv(at)));
				}
			}
			if (lights.size() > 200) {
				std::nth_element(lights.begin(), lights.begin() + lights.size() / 2, lights.end());
				const Color seen = color * one.control->get_self_modulate() * one.control->get_modulate();
				if (contrast(light(seen), lights[lights.size() / 2]) < 1.5f) {
					tell(one, 4, "hardly stands out from what is behind it");
				}
			}
		}
	}
	last = now;
	return said;
}
