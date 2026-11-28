#include <SoapySDR/Device.hpp>
#include <SoapySDR/Registry.hpp>
#include <SoapySDR/Logger.h>
#include <cstdio>
#include <string>
#include "Cariboulite.hpp"

// strtol()/sscanf() are redirected to the glibc >= 2.38 C23 variants by newer
// toolchains, which the target's glibc does not provide: parse by hand instead
static int parseInt(const std::string &s)
{
    size_t i = 0;
    int sign = 1;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) sign = (s[i++] == '-') ? -1 : 1;
    int value = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++)
        value = value * 10 + (s[i] - '0');
    return sign * value;
}


/***********************************************************************
 * Find available devices
 **********************************************************************/
SoapySDR::KwargsList findCariboulite(const SoapySDR::Kwargs &args)
{
    int count = 0;
    hat_board_info_st board_info;
    std::vector<SoapySDR::Kwargs> results;

	SoapySDR_logf(SOAPY_SDR_DEBUG, "Printing 'findCariboulite' Request:");
	for (auto const &pair: args) {
        SoapySDR_logf(SOAPY_SDR_DEBUG, "    {%s: %s}", pair.first.c_str(), pair.second.c_str());
    }

	// Library Version
    cariboulite_lib_version_st lib_version;
    cariboulite_lib_version(&lib_version);
    
    SoapySDR_logf(SOAPY_SDR_DEBUG, "CaribouLite Lib v%d.%d rev %d", 
                lib_version.major_version, lib_version.minor_version, lib_version.revision);

	// Detect CaribouLite board
    if ( ( count = hat_detect_board(&board_info) ) <= 0)
    {
        SoapySDR_logf(SOAPY_SDR_DEBUG, "No Cariboulite boards found");
        return results;
    }
    
	// to support for two channels, each CaribouLite detected will be identified as
	// two boards for the SoapyAPI
    int devId = 0;
    for (int i = 0; i < count; i++) 
    {
        // make sure its our board
        if (!strcmp(board_info.product_name, "CaribouLite RPI Hat") &&
            (board_info.numeric_product_id == system_type_cariboulite_full ||
             board_info.numeric_product_id == system_type_cariboulite_ism))
        {
            for (int ch = 0; ch < 2; ch ++)
            {
                SoapySDR::Kwargs soapyInfo;

                // Construct serial numbers and labels
                char serialbuf[16];
                snprintf(serialbuf, sizeof(serialbuf), "%x",
                         (unsigned)((board_info.numeric_serial_number << 1) | ch));
                std::string serialstr(serialbuf);
                std::string label = std::string(ch ? "CaribouLite HiF" : "CaribouLite S1G") +
                                    "[" + serialstr + "]";

                SoapySDR_logf(SOAPY_SDR_DEBUG, "Serial %s", serialstr.c_str());        

                soapyInfo["device_id"] = std::to_string(devId);
                soapyInfo["label"] = label;
                soapyInfo["serial"] = serialstr;
                soapyInfo["name"] = board_info.product_name;
                soapyInfo["vendor"] = board_info.product_vendor;
                soapyInfo["uuid"] = board_info.product_uuid;
                soapyInfo["version"] = board_info.product_version;
                soapyInfo["channel"] = ch?"HiF":"S1G";
                devId++;

                results.push_back(soapyInfo);
            }
        }
    }
   
	// keys carrying an empty value are not a filter: clients like SoapyRemote
	// pass them around, so only non-empty values select a device
	auto argRequested = [&args](const char *key) -> bool
	{
		std::map<std::string, std::string>::const_iterator it = args.find(key);
		return (it != args.end()) && !it->second.empty();
	};

	// no filterring specified, return all results
    if (!argRequested("serial") &&
		!argRequested("label") &&
		!argRequested("device_id") &&
		!argRequested("channel")) return results;

	// filter the return according to the "serial" or "label" or "device_id"
    std::vector<SoapySDR::Kwargs> filteredResults;

	// requested device number (devNum)
    int req_dev_num = 			argRequested("device_id") ? parseInt(args.at("device_id")) : -1;
	std::string req_serial = 	argRequested("serial") 	? args.at("serial") : "";
	std::string req_label = 	argRequested("label") 	? args.at("label") : "";
	std::string req_channel = 	argRequested("channel") 	? args.at("channel") : "";

	// search for the requested devNum within the un-filterred results
    for (size_t i = 0; i < results.size(); i++)
    {
		SoapySDR::Kwargs curArgs = results[i];
		int curDevNum = parseInt(curArgs.at("device_id"));
		std::string curSerial = curArgs.at("serial");
		std::string curLabel = curArgs.at("label");
		std::string curChannel = curArgs.at("channel");
		
		if ((req_dev_num >= 0 && curDevNum == req_dev_num) ||
			(!req_serial.empty() && curSerial == req_serial) ||
			(!req_label.empty() && curLabel == req_label) ||
			(!req_channel.empty() && curChannel == req_channel))
		{
			filteredResults.push_back(curArgs);
		}
    }

    return filteredResults;
}

/***********************************************************************
 * Make device instance
 **********************************************************************/
SoapySDR::Device *makeCariboulite(const SoapySDR::Kwargs &args)
{
    return new Cariboulite(args);
}

/***********************************************************************
 * Registration
 **********************************************************************/
static SoapySDR::Registry registerCariboulite("Cariboulite", &findCariboulite, &makeCariboulite, SOAPY_SDR_ABI_VERSION);