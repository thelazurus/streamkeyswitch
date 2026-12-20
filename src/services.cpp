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

struct ServerOption {
	QString name;
	QString url;
};

// The server list rtmp_common offers for `service` in Settings → Stream.
QList<ServerOption> serverOptions(const QString &service)
{
	QList<ServerOption> options;
	obs_properties_t *props = obs_get_service_properties("rtmp_common");
	if (!props)
		return options;

	obs_data_t *settings = obs_data_create();
	obs_data_set_bool(settings, "show_all", true);
	obs_data_set_string(settings, "service", service.toUtf8().constData());
	// Show every service first, then select ours: selecting a service is what
	// makes rtmp_common fill in its server list.
	if (obs_property_t *showAll = obs_properties_get(props, "show_all"))
		obs_property_modified(showAll, settings);
	if (obs_property_t *serviceList = obs_properties_get(props, "service"))
		obs_property_modified(serviceList, settings);

	if (obs_property_t *servers = obs_properties_get(props, "server")) {
		size_t count = obs_property_list_item_count(servers);
		for (size_t i = 0; i < count; i++) {
			const char *url = obs_property_list_item_string(servers, i);
			const char *name = obs_property_list_item_name(servers, i);
			if (url && *url)
				options.append({QString::fromUtf8(name ? name : url), QString::fromUtf8(url)});
		}
	}
	obs_data_release(settings);
	obs_properties_destroy(props);
	return options;
}

} // namespace

QString resolveServiceServer(const QString &service, const QString &server)
{
	const QString wanted = server.trimmed();
	const QList<ServerOption> options = serverOptions(service);
	if (options.isEmpty()) {
		blog(LOG_WARNING, "[streamkeyswitch] OBS listed no servers for service '%s'",
		     service.toUtf8().constData());
		return wanted;
	}
	if (wanted.isEmpty() || wanted.compare("auto", Qt::CaseInsensitive) == 0)
		return options.first().url;
	for (const auto &o : options) {
		if (o.url == wanted)
			return o.url;
	}
	for (const auto &o : options) {
		if (o.name.compare(wanted, Qt::CaseInsensitive) == 0)
			return o.url;
	}
	return wanted;
}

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
