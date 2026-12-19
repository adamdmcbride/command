// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
// Port of Pyrogenesis CParamNode::ApplyLayer (see param_node.h).
#include "zeroad/param_node.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace zeroad {

namespace {

std::vector<std::string> SplitTokens(std::string_view s) {
	std::vector<std::string> out;
	size_t i = 0;
	while (i < s.size()) {
		while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
		const size_t start = i;
		while (i < s.size() && !(s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
		if (i > start) out.emplace_back(s.substr(start, i - start));
	}
	return out;
}

enum class Op { None, Add, Mul, MulRound };

}  // namespace

void ParamNode::ApplyLayer(const XmlElement& element, const Warn& warn) {
	const std::string& name = element.name;
	bool replacing = false, filtering = false, merging = false;
	Op op = Op::None;

	for (const auto& [key, val] : element.attributes) {
		if (key == "disable") {
			children_.erase(name);
			return;
		} else if (key == "replace") {
			replacing = true;
			children_.erase(name);
		} else if (key == "filtered") {
			filtering = true;
		} else if (key == "merge") {
			if (children_.find(name) == children_.end()) return;
			merging = true;
		} else if (key == "op") {
			if (val == "add") op = Op::Add;
			else if (val == "mul") op = Op::Mul;
			else if (val == "mul_round") op = Op::MulRound;
			else if (warn) warn("Invalid op '" + val + "' on " + name);
		}
	}

	ParamNode& node = children_[name];
	bool hasSetValue = false;

	for (const auto& [key, val] : element.attributes) {
		if (key == "datatype" && val == "tokens") {
			const std::vector<std::string> oldTokens = replacing ? std::vector<std::string>{} : SplitTokens(node.value_);
			const std::vector<std::string> newTokens = SplitTokens(element.text);
			std::vector<std::string> tokens = oldTokens;
			for (const std::string& t : newTokens) {
				if (!t.empty() && t[0] == '-') {
					const std::string_view stripped = std::string_view(t).substr(1);
					const auto it = std::find(tokens.begin(), tokens.end(), stripped);
					if (it != tokens.end()) tokens.erase(it);
					else if (warn) warn("Could not remove token '" + std::string(stripped) + "' from " + name);
				} else if (std::find(oldTokens.begin(), oldTokens.end(), t) == oldTokens.end()) {
					tokens.push_back(t);
				}
			}
			std::string joined;
			for (size_t i = 0; i < tokens.size(); ++i) {
				if (i) joined += ' ';
				joined += tokens[i];
			}
			node.value_ = std::move(joined);
			hasSetValue = true;
			break;
		}
	}

	if (op != Op::None) {
		const Fixed oldval = node.ToFixed();
		const Fixed mod = Fixed::FromString(element.text);
		switch (op) {
		case Op::Add: node.value_ = (oldval + mod).ToString(); break;
		case Op::Mul: node.value_ = oldval.Multiply(mod).ToString(); break;
		case Op::MulRound: node.value_ = Fixed::FromInt(oldval.Multiply(mod).ToIntRoundToNearest()).ToString(); break;
		case Op::None: break;
		}
		hasSetValue = true;
	}

	if (!hasSetValue && !merging) node.value_ = element.text;

	Children kept;
	for (const XmlElement& child : element.children) {
		node.ApplyLayer(child, warn);
		if (filtering) {
			const auto it = node.children_.find(child.name);
			if (it != node.children_.end()) {
				kept.insert_or_assign(child.name, std::move(it->second));
				node.children_.erase(it);
			}
		}
	}
	if (filtering) node.children_.swap(kept);

	for (const auto& [key, val] : element.attributes) {
		if (key == "replace" || key == "op" || key == "merge" || key == "filtered") continue;
		node.children_["@" + key].value_ = val;
	}
}

const ParamNode* ParamNode::Child(std::string_view name) const {
	const auto it = children_.find(name);
	return it == children_.end() ? nullptr : &it->second;
}

const ParamNode* ParamNode::Find(std::string_view path) const {
	const ParamNode* n = this;
	while (n && !path.empty()) {
		const size_t slash = path.find('/');
		n = n->Child(path.substr(0, slash));
		if (slash == std::string_view::npos) break;
		path.remove_prefix(slash + 1);
	}
	return n;
}

int32_t ParamNode::ToInt() const { return static_cast<int32_t>(std::strtol(value_.c_str(), nullptr, 10)); }
float ParamNode::ToFloat() const { return std::strtof(value_.c_str(), nullptr); }

std::string ParamNode::Dump() const {
	std::string out;
	DumpInto(out, "");
	return out;
}

void ParamNode::DumpInto(std::string& out, const std::string& prefix) const {
	for (const auto& [name, child] : children_) {
		const std::string path = prefix.empty() ? name : prefix + "/" + name;
		out += path;
		out += '=';
		out += child.value_;
		out += '\n';
		child.DumpInto(out, path);
	}
}

}  // namespace zeroad
