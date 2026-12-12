// SPDX-License-Identifier: GPL-2.0-only
// Part of MarvellW8897Controller in the native-only target.
private:
    friend class OrchardInfra;
    orchard::wifi::ChannelPlan countryPlan{};
    int radioState=-1;
    IO80211WorkQueue *wifiQueue=nullptr;
    OrchardInfra *wifi=nullptr;
    bool wifiAttached=false, wifiBound=false, wifiStarted=false;
    CCPipe *logs=nullptr,*snapshots=nullptr;
    bool logsStarted=false,snapshotsStarted=false;
    CCLogStream *logger=nullptr;
    CCStream *faultStream=nullptr;
    CCFaultReporter *faults=nullptr;
    IO80211FaultReporter *reporter=nullptr;
    bool prepareWifi();
    bool bindWifi(IONetworkInterface **);
    void detachWifi();
public:
    bool init(OSDictionary *) override;
    void free() override;
    bool createWorkQueue() override { return wifiQueue!=nullptr; }
    IO80211WorkQueue *getWorkQueue() const override { return wifiQueue; }
    IOWorkLoop *getWorkLoop() const override { return wifiQueue; }
    IONetworkInterface *createInterface() override;
    bool isCommandProhibited(int) override { return __atomic_load_n(&fStopping,__ATOMIC_ACQUIRE); }
    SInt32 handleCardSpecific(IO80211SkywalkInterface *,unsigned long,void *,bool) override {
        return kIOReturnUnsupported;
    }
    CCLogStream *getLogger() const override { return logger; }
    CommonFaultReporter *getFaultReporterFromDriver() override { return reporter; }
    IOReturn getDRIVER_VERSION(IO80211SkywalkInterface *,apple80211_version_data *) override;
    IOReturn getHARDWARE_VERSION(IO80211SkywalkInterface *,apple80211_version_data *) override;
    IOReturn getCARD_CAPABILITIES(IO80211SkywalkInterface *,apple80211_capability_data *) override;
    IOReturn getPOWER(IO80211SkywalkInterface *,apple80211_power_data *) override;
    IOReturn setPOWER(IO80211SkywalkInterface *,apple80211_power_data *) override;
    IOReturn getCOUNTRY_CODE(IO80211SkywalkInterface *,apple80211_country_code_data *) override;
    IOReturn setCOUNTRY_CODE(IO80211SkywalkInterface *,apple80211_country_code_data *) override;
    IOReturn setGET_DEBUG_INFO(IO80211SkywalkInterface *,apple80211_debug_command *) override {
        return kIOReturnUnsupported;
    }
