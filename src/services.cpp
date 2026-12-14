#include "services.hpp"

#include <obs.h>

namespace {

void appendListItems(obs_property_t *list, QStringList &names)
{
	if (!list)
		return;
	size_t count = obs_property_list_item_count(list);
	for (size_t i = 0; i < count; i++) {
		const char *name = obs_property_list_item_string(list, i);
		if (name && *name && !names.contains(QString::fromUtf8(name)))
			names << QString::fromUtf8(name);
	}
}

QStringList loadServiceNames()
{
	QStringList names;
	obs_properties_t *props = obs_get_service_properties("rtmp_common");
	if (!props)
		return names;

	appendListItems(obs_properties_get(props, "service"), names);
	const qsizetype common = names.size();

	// By default only "common" services are listed; toggling show_all makes
	// rtmp_common repopulate the list with every service it knows.
	if (obs_property_t *showAll = obs_properties_get(props, "show_all")) {
		obs_data_t *settings = obs_data_create();
		obs_data_set_bool(settings, "show_all", true);
		obs_property_modified(showAll, settings);
		obs_data_release(settings);
		appendListItems(obs_properties_get(props, "service"), names);
	}

	obs_properties_destroy(props);
	names.removeAll("Custom");
	blog(LOG_INFO, "[streamkeyswitch] %d built-in streaming services known (%d common)", (int)names.size(),
	     (int)common);
	return names;
}

} // namespace

const QStringList &knownServiceNames()
{
	// Loaded on first use (after rtmp-services has loaded its service list).
	static const QStringList names = loadServiceNames();
	return names;
}

bool isKnownService(const QString &name)
{
	if (name.isEmpty() || name == "Custom")
		return true;
	const QStringList &names = knownServiceNames();
	// If the list could not be read at all, don't block switching.
	return names.isEmpty() || names.contains(name);
}
