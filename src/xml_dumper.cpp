#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/xml_dumper.h>

#include <format>
#include <fstream>

namespace wwiser {
namespace {

void append_escaped(std::string& out, std::string_view text) {
    for (const char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            default: out += c; break;
        }
    }
}

void append_open(std::string& out, std::string_view tag, const Attributes& attributes, std::size_t depth) {
    out.append(depth, '\t');
    out += '<';
    out += tag;
    for (const auto& [key, value] : attributes) {
        out += ' ';
        out += key;
        out += "=\"";
        append_escaped(out, value);
        out += '"';
    }
}

void append_close(std::string& out, std::string_view tag, std::size_t depth) {
    out.append(depth, '\t');
    out += "</";
    out += tag;
    out += ">\n";
}

// The parts of a field are its children.
void append_field(std::string& out, const Field& field, std::size_t depth) {
    append_open(out, field.tag(), field.attributes(), depth);
    const auto parts = field.parts();
    if (parts.empty()) {
        out += "/>\n";
        return;
    }
    out += ">\n";
    for (std::size_t i = 0; i < parts.size(); ++i) {
        append_open(out, field.tag(), FieldRef(field, i).attributes(), depth + 1);
        out += "/>\n";
    }
    append_close(out, field.tag(), depth);
}

void append_node(std::string& out, const Node& node, std::size_t depth) {
    if (node.kind() == NodeKind::Field) {
        append_field(out, static_cast<const Field&>(node), depth);
        return;
    }
    append_open(out, node.tag(), node.attributes(), depth);
    if (node.children().empty()) {
        out += "/>\n";
        return;
    }
    out += ">\n";
    for (const auto& child : node.children()) {
        append_node(out, *child, depth + 1);
    }
    append_close(out, node.tag(), depth);
}

}  // namespace

void write_xml(std::span<const Root* const> banks, std::ostream& out) {
    for (const Root* bank : banks) {
        std::string text;
        append_node(text, *bank, 0);
        out << text;
    }
}

void write_xml_file(std::span<const Root* const> banks, const std::filesystem::path& file) {
    std::ofstream out(file, std::ios::binary);
    if (!out) {
        throw Error(std::format("can't write {}", path_to_utf8(file)));
    }
    write_xml(banks, out);
}

}  // namespace wwiser
