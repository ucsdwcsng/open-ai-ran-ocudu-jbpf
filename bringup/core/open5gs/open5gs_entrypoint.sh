#! /bin/bash
# Entrypoint of the Open5GS container (from edgeric-ocudu-jbpf, without the web UI). Fills in the configuration
# from the environment (open5gs.env), starts MongoDB, creates the UE tunnel, loads the subscribers, and runs
# the command given (5gc -c open5gs-5gc.yml).

export UE_GATEWAY_IP="${UE_IP_BASE}.1/24"
export UE_IP_RANGE="${UE_IP_BASE}.0/24"

envsubst < open5gs-5gc.yml.in > open5gs-5gc.yml

# Dummy interfaces on the localhost range for the Open5GS functions to bind to.
for IP in {2..22}
do
    ip link add name lo$IP type dummy
    ip ad ad 127.0.0.$IP/24 dev lo$IP
    ip link set lo$IP up
done

mkdir -p /data/db && mongod --logpath /tmp/mongodb.log &

# Open5GS does not start correctly before MongoDB answers.
while ! ( nc -zv $MONGODB_IP 27017 2>&1 >/dev/null )
do
    echo waiting for mongodb
    sleep 1
done

python3 setup_tun.py --ip_range ${UE_IP_RANGE}
if [ $? -ne 0 ]
then
    echo "Failed to setup ogstun and routing"
    exit 1
fi

# SUBSCRIBER_DB is a .csv path or one subscriber as a string (see add_users.py). The keys are not printed.
python3 add_users.py --mongodb ${MONGODB_IP} --subscriber_data "${SUBSCRIBER_DB}" > /tmp/add_users.log 2>&1
if [ $? -ne 0 ]
then
    echo "Failed to add subscribers to database (/tmp/add_users.log)"
    exit 1
fi
echo "subscribers loaded: $(grep -c "'imsi'\|ObjectId\|already exists" /tmp/add_users.log) log line(s)"

sysctl -w net.ipv4.ip_forward=1 >/dev/null

if $DEBUG
then
    exec stdbuf -o L gdb -batch -ex=run -ex=bt --args $@
else
    exec stdbuf -o L $@
fi
