#pragma once

#include "../Builders/ColorBuilder.h"
#include "../Utils/TypeCaster.h"
#include "DynamicValue.h"
#include "WallpaperEngine/Logging/Log.h"

#include <iomanip>
#include <map>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <utility>

namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Data::Utils;
using namespace WallpaperEngine::Data::Builders;

struct PropertyData {
    std::string name;
    std::string text;
};

struct SliderData {
    float min;
    float max;
    float step;
};

struct ComboData {
    std::map<std::string, std::string> values;
    /** The author wrote numbers, and web pages expect to get them back */
    bool numeric = false;
};

class Property : public DynamicValue, public TypeCaster, public PropertyData {
public:
    explicit Property (PropertyData data) : DynamicValue (), TypeCaster (), PropertyData (std::move (data)) { }

    using DynamicValue::update;
    virtual void update (const std::string& value, UpdateSource source) = 0;
    /** The value as web pages get it. Most are text */
    [[nodiscard]] virtual nlohmann::json toWeb () const { return this->toString (); }
    [[nodiscard]] virtual std::string dump () const = 0;
    /** Structured equivalent of dump(), for --list-properties --format=json */
    [[nodiscard]] virtual nlohmann::json dumpJson () const = 0;
};

class PropertySlider final : public Property, SliderData {
public:
    PropertySlider (PropertyData data, SliderData sliderData, const float value) :
	Property (std::move (data)), SliderData (sliderData) {
	this->Property::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override { this->update (std::stof (value), source); }

    [[nodiscard]] nlohmann::json toWeb () const override {
	// a float has about 7 digits, the rest would only be noise like 0.30000001192092896
	std::ostringstream ss;
	ss << std::setprecision (7) << this->getFloat ();
	return std::stod (ss.str ());
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - slider" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tMin: " << this->min << std::endl
	   << "\tMax: " << this->max << std::endl
	   << "\tStep: " << this->step << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	return { { "type", "slider" }, { "text", this->text }, { "min", this->min },
		 { "max", this->max }, { "step", this->step }, { "value", this->getFloat () } };
    }
};

class PropertyBoolean final : public Property {
public:
    explicit PropertyBoolean (PropertyData data, const bool value) : Property (std::move (data)) {
	this->Property::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	this->update (value == "true" || value == "1", source);
    }

    [[nodiscard]] nlohmann::json toWeb () const override { return this->getBool (); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - boolean" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	return { { "type", "boolean" }, { "text", this->text }, { "value", this->getBool () } };
    }
};

class PropertyColor final : public Property {
public:
    explicit PropertyColor (PropertyData data, const std::string& value) : Property (std::move (data)) {
	this->PropertyColor::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	this->update (ColorBuilder::parse (value), source);
    }

    [[nodiscard]] nlohmann::json toWeb () const override {
	// "r g b" from 0 to 1
	const auto& colour = this->getVec4 ();
	std::ostringstream ss;
	ss << colour.r << " " << colour.g << " " << colour.b;
	return ss.str ();
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - color" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	const auto& colour = this->getVec3 ();

	return { { "type", "color" },
		 { "text", this->text },
		 { "value", { { "r", colour.r }, { "g", colour.g }, { "b", colour.b } } } };
    }
};

class PropertyCombo final : public Property, ComboData {
public:
    PropertyCombo (PropertyData data, ComboData comboData, const std::string& value) :
	Property (std::move (data)), ComboData (std::move (comboData)) {
	this->PropertyCombo::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	if (this->values.contains (value) == false) {
	    sLog.error ("Combo value not found in combo options: ", value);
	    return;
	}

	// search for the value in the combo options or default to the textual value
	this->DynamicValue::update (value, source);
    }

    [[nodiscard]] nlohmann::json toWeb () const override {
	if (this->numeric) {
	    try {
		return std::stoi (this->toString ());
	    } catch (const std::exception&) { }
	}
	return this->toString ();
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - combo" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl
	   << "Values: " << std::endl;

	for (const auto& [key, value] : this->values) {
	    ss << "\t\t" << key << " = " << value << std::endl;
	}

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	nlohmann::json options = nlohmann::json::object ();

	for (const auto& [key, value] : this->values) {
	    options[key] = value;
	}

	return { { "type", "combo" }, { "text", this->text }, { "value", this->toString () }, { "options", options } };
    }
};

class PropertyText final : public Property {
public:
    explicit PropertyText (PropertyData data) : Property (std::move (data)) { }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string toString () const override { return this->text; }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - text" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	return { { "type", "text" }, { "text", this->text }, { "value", this->toString () } };
    }
};

class PropertySceneTexture final : public Property {
public:
    explicit PropertySceneTexture (PropertyData data, const std::string& value) : Property (std::move (data)) {
	this->PropertySceneTexture::update (value, UpdateSource::Initialization);
    }

    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - scene texture" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->m_value << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	return { { "type", "scenetexture" }, { "text", this->text }, { "value", this->m_value } };
    }

private:
    std::string m_value;
};

class PropertyFile final : public Property {
public:
    PropertyFile (PropertyData data, const std::string& value, const bool directory, std::string type) :
	Property (std::move (data)), isDirectory (directory), fileType (std::move (type)) {
	this->PropertyFile::update (value, UpdateSource::Initialization);
    }

    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - file" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->m_value << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	return { { "type", this->isDirectory ? "directory" : "file" },
		 { "text", this->text },
		 { "value", this->toString () } };
    }

    const bool isDirectory;
    /** "image" or "video", for directories */
    const std::string fileType;

private:
    std::string m_value;
};

class PropertyTextInput final : public Property {
public:
    explicit PropertyTextInput (PropertyData data, const std::string& value) : Property (std::move (data)) {
	this->PropertyTextInput::update (value, UpdateSource::Initialization);
    }

    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - textinput" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->m_value << std::endl;

	return ss.str ();
    }

    [[nodiscard]] nlohmann::json dumpJson () const override {
	return { { "type", "textinput" }, { "text", this->text }, { "value", this->m_value } };
    }

private:
    std::string m_value;
};
}