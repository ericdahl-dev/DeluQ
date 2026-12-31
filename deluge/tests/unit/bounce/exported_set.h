// For the tests of an export: its set for Live read back as another program would, by a reader that shares nothing with the writer (live_set_xml.cpp).
// It refuses what isn't well-formed: a tag closed by another, an attribute twice, a bare & or <, bytes that aren't UTF-8.
#pragma once
#include "CppUTest/TestHarness.h"
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace exported {

inline std::string bytesOf(std::filesystem::path const& path) {
	std::ifstream in(path, std::ios::binary);
	CHECK_TEXT(in.good(), path.c_str());
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// What is in a gzip file of stored blocks.
inline std::string unzipped(std::string const& file) {
	auto const number = [&](size_t at, int bytes) {
		uint32_t sum = 0;
		for (int i = 0; i < bytes; i++) {
			sum |= uint32_t(uint8_t(file.at(at + i))) << (8 * i);
		}
		return sum;
	};
	CHECK(file.size() > 18);
	UNSIGNED_LONGS_EQUAL(0x00088B1F, number(0, 4)); // deflated, no name
	std::string all;
	size_t at = 10;
	for (bool last = false; !last;) {
		uint8_t const kind = uint8_t(file.at(at));
		CHECK_TEXT(kind <= 1, "not a stored block");
		last = kind == 1;
		uint32_t const count = number(at + 1, 2);
		UNSIGNED_LONGS_EQUAL(count ^ 0xFFFF, number(at + 3, 2));
		CHECK(at + 5 + count <= file.size());
		all.append(file, at + 5, count);
		at += 5 + count;
	}
	uint32_t crc = 0xFFFFFFFF;
	for (char const c : all) {
		for (int bit = 0; bit < 8; bit++) {
			bool const odd = ((crc ^ (uint8_t(c) >> bit)) & 1) != 0;
			crc = (crc >> 1) ^ (odd ? 0xEDB88320 : 0);
		}
	}
	UNSIGNED_LONGS_EQUAL(crc ^ 0xFFFFFFFF, number(at, 4));
	UNSIGNED_LONGS_EQUAL(all.size(), number(at + 4, 4));
	UNSIGNED_LONGS_EQUAL(file.size(), at + 8);
	return all;
}

struct Tag {
	std::string name;
	std::vector<std::pair<std::string, std::string>> attributes;
	std::vector<Tag> inside;

	[[nodiscard]] std::string attribute(std::string const& wanted) const {
		for (auto const& [key, is] : attributes) {
			if (key == wanted) {
				return is;
			}
		}
		FAIL((name + " has no " + wanted).c_str());
		return "";
	}
	/// The one tag at this path: "Name/UserName".
	[[nodiscard]] Tag const& at(std::string const& path) const {
		std::string const first = path.substr(0, path.find('/'));
		Tag const* found = nullptr;
		for (Tag const& tag : inside) {
			if (tag.name == first) {
				CHECK_TEXT(found == nullptr, (name + " has more than one " + first).c_str());
				found = &tag;
			}
		}
		CHECK_TEXT(found != nullptr, (name + " has no " + first).c_str());
		return path.size() == first.size() ? *found : found->at(path.substr(first.size() + 1));
	}
	/// The Value of the one at this path.
	[[nodiscard]] std::string value(std::string const& path) const { return at(path).attribute("Value"); }
	/// Of this and all in it.
	void each(std::function<void(Tag const&)> const& see) const {
		see(*this);
		for (Tag const& tag : inside) {
			tag.each(see);
		}
	}
	[[nodiscard]] std::vector<Tag const*> all(std::string const& wanted) const {
		std::vector<Tag const*> found;
		each([&](Tag const& tag) {
			if (tag.name == wanted) {
				found.push_back(&tag);
			}
		});
		return found;
	}
};

class XmlReader {
public:
	explicit XmlReader(std::string text) : text_(std::move(text)) {}
	Tag read() {
		std::string const first = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
		STRCMP_EQUAL(first.c_str(), text_.substr(0, first.size()).c_str());
		at_ = first.size();
		Tag root = tag();
		space();
		UNSIGNED_LONGS_EQUAL(text_.size(), at_);
		return root;
	}

private:
	[[nodiscard]] char next() const {
		CHECK_TEXT(at_ < text_.size(), "the XML ends too soon");
		return text_[at_];
	}
	void take(std::string const& wanted) {
		CHECK_TEXT(text_.compare(at_, wanted.size(), wanted) == 0, (wanted + " expected at: " + text_.substr(at_, 60)).c_str());
		at_ += wanted.size();
	}
	void space() {
		while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\n' || text_[at_] == '\t')) {
			at_++;
		}
	}
	std::string name() {
		size_t const from = at_;
		while (std::isalnum(uint8_t(next())) != 0 || next() == '.' || next() == '_') {
			at_++;
		}
		CHECK_TEXT(at_ > from && std::isalpha(uint8_t(text_[from])) != 0, ("a name expected at: " + text_.substr(from, 60)).c_str());
		return text_.substr(from, at_ - from);
	}
	std::string attributeValue() {
		std::string is;
		take("\"");
		while (next() != '"') {
			uint8_t const c = uint8_t(next());
			CHECK_TEXT(c >= ' ' && c != '<', "a character that an attribute can't have");
			if (c == '&') {
				bool known = false;
				for (auto const& [word, meant] : std::map<std::string, char>{{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}}) {
					if (!known && text_.compare(at_, word.size(), word) == 0) {
						is += meant;
						at_ += word.size();
						known = true;
					}
				}
				CHECK_TEXT(known, "a bare &");
				continue;
			}
			int const more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
			CHECK_TEXT(more >= 0, "not UTF-8");
			is += char(c);
			at_++;
			for (int i = 0; i < more; i++) {
				CHECK_TEXT((uint8_t(next()) & 0xC0) == 0x80, "not UTF-8");
				is += text_[at_++];
			}
		}
		take("\"");
		return is;
	}
	Tag tag() {
		space();
		take("<");
		Tag all;
		all.name = name();
		for (space(); next() != '/' && next() != '>'; space()) {
			std::string const key = name();
			for (auto const& known : all.attributes) {
				CHECK_TEXT(known.first != key, (key + " twice").c_str());
			}
			take("=");
			all.attributes.emplace_back(key, attributeValue());
		}
		if (next() == '/') {
			take("/>");
			return all;
		}
		take(">");
		for (space(); text_.compare(at_, 2, "</") != 0; space()) {
			all.inside.push_back(tag());
		}
		take("</" + all.name + ">");
		return all;
	}

	std::string text_;
	size_t at_ = 0;
};
inline Tag readXml(std::string const& text) {
	return XmlReader(text).read();
}
inline Tag readSet(std::filesystem::path const& path) {
	return readXml(unzipped(bytesOf(path)));
}

} // namespace exported
