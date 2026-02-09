#include "LinkLayerLow.h"

#include "LinkLayer.h"
#include "../NetworkDriver.h"
#include "../../../DataStructures/DataBuffer.h"
#include "../../../General/Configuration.h"
#include "../../../General/Logger.h"

#include <iostream>

std::unique_ptr<DataEncoderDecoder> DataEncoderDecoder::CreateEncoderDecoder(const Configuration& config)
{
    int encoderDecoderConfig = config.get(Configuration::LINK_LAYER_LOW_DATA_ENCODER_DECODER);
    if (encoderDecoderConfig == 1)
    {
        return std::make_unique<HammingDataEncoderDecoder>();
    }
    else if (encoderDecoderConfig == 2)
    {
        return std::make_unique<CRCDataEncoderDecoder>();
    }
    else
    {
        return std::make_unique<PassthroughDataEncoderDecoder>();
    }
}


DynamicDataBuffer PassthroughDataEncoderDecoder::encode(const DynamicDataBuffer& data) const
{
    return data;
}

std::pair<bool, DynamicDataBuffer> PassthroughDataEncoderDecoder::decode(const DynamicDataBuffer& data) const
{
    return std::pair<bool, DynamicDataBuffer>(true, data);
}


//===================================================================
// Hamming Encoder decoder implementation 
//===================================================================
HammingDataEncoderDecoder::HammingDataEncoderDecoder()
{
    // À faire TP1 (si Hamming demandé)
	//Logger log(std::cout);
	//log << "Hamming Encoder Decoder created" << std::endl;
}

HammingDataEncoderDecoder::~HammingDataEncoderDecoder()
{
    // À faire TP1 (si Hamming demandé)
	//Logger log(std::cout);
	//log << "Hamming Encoder Decoder destroyed" << std::endl;
}

DynamicDataBuffer HammingDataEncoderDecoder::encode(const DynamicDataBuffer& data) const
{
    // À faire TP1 (si Hamming demandé)
	//Logger log(std::cout);
	//log << "Encoding data with Hamming Encoder Decoder" << std::endl;
    return data;
}

std::pair<bool, DynamicDataBuffer> HammingDataEncoderDecoder::decode(const DynamicDataBuffer& data) const
{
    // À faire TP1 (si Hamming demandé)
	//Logger log(std::cout);
	//log << "Decoding data with Hamming Encoder Decoder" << std::endl;
    return std::pair<bool, DynamicDataBuffer>(true, data);
}



//===================================================================
// CRC Encoder decoder implementation
//===================================================================
CRCDataEncoderDecoder::CRCDataEncoderDecoder()
{
	//Logger log(std::cout);
	//log << "CRC Encoder Decoder created" << std::endl;
    // À faire TP1 (si CRC demandé)
}

CRCDataEncoderDecoder::~CRCDataEncoderDecoder()
{
	//Logger log(std::cout);
	//log << "CRC Encoder Decoder destroyed" << std::endl;
    // À faire TP1 (si CRC demandé)
}

DynamicDataBuffer CRCDataEncoderDecoder::encode(const DynamicDataBuffer& data) const
{
    // À faire TP1 (si CRC demandé)
	Logger log(std::cout);

    //Buffer de sortie : Taille de la donnée d'entrée + la taille du CRC
    DynamicDataBuffer out(data.size() + sizeof(uint32_t));

	//Remplir le début du buffer avec les données d'entrée
	out.write(data.size(), data.data(), 0); 

    log << "Donnees envoyees : " << data.data() << std::endl;

	// Calculer le CRC de data et l'ajouter a la fin de out
	uint32_t crc = calculerCRC(data); // Calculer le CRC de data

    //Log à afficher pour débug
	log << "CRC envoyé : " << crc << std::endl;
    log << "--------------ENVOI DES DONNEES--------------" << std::endl;
	out.write(crc, data.size()); // Ajouter le CRC a la fin de out (décalage de data.size())
    return out;
}

uint32_t CRCDataEncoderDecoder::calculerCRC(const DynamicDataBuffer& data) const
{
    //TODO: À faire TP1 (si CRC demandé)
    //Logger log(std::cout);
    //log << "Calculating CRC for data" << std::endl;

    /*-------------------------------------------------------------------------------------------------------------------------------|
    // Source du pseudo-code utilisé: https://en.wikipedia.org/wiki/Computation_of_cyclic_redundancy_checks section "Implémentation"-|
    ---------------------------------------------------------------------------------------------------------------------------------|
    */

    const uint8_t* payload = data.data(); // Acceder aux octets de data pour calculer le CRC
	uint32_t size = data.size();

	const uint32_t polynomial = 0xEDB88320; // Polynome utilisé pour le calcul du CRC (standard CRC-32)
    uint32_t crc = 0xFFFFFFFF; // Initialiser le CRC à une valeur de départ

    // Octet par octet
    for (uint32_t indiceOctet = 0; indiceOctet < size; indiceOctet++) {
		crc = crc ^ payload[indiceOctet];  //^ est le XOR bit à bit

        // bit par bit
        for (int j = 0; j < 8; j++) {
            if (crc & 1) {
                crc = (crc >> 1) ^ polynomial;  //
            }
            else {
                crc = crc >> 1;
            }
        }
    }

    return ~crc; // Retourner le CRC calculé
}

std::pair<bool, DynamicDataBuffer> CRCDataEncoderDecoder::decode(const DynamicDataBuffer& data) const
{
    // À faire TP1 (si CRC demandé)
	Logger log(std::cout);
	//log << "Decoding data with CRC Encoder Decoder" << std::endl;

    if (data.size() < sizeof(uint32_t)) {
        return { false, {} }; //Buffer non valide! on retourne faux
    }

	//On va chercher les données brutes reçues sans le CRC
	uint32_t tailleDonnees = data.size() - sizeof(uint32_t); // Taille des données (data.size()) sans le CRC (sizeof(uint32_t))
	DynamicDataBuffer payload(tailleDonnees, data.data());

	log << "------------RECEPTION DES DONNEES------------" << std::endl;

    //On récupere les 4 octets de CRC reçus
	uint32_t crcRecu = data.read<uint32_t>(tailleDonnees);

	//Calculer le CRC des données reçues
	uint32_t crcCalcule = calculerCRC(payload);

	log << "Donnees reçues : " << payload.data() << std::endl;
	log << "CRC recu : " << crcRecu << std::endl;
	log << "CRC calcule : " << crcCalcule << std::endl;

    //Comparaison des deux CRC
	if (crcCalcule != crcRecu) {
		log << "Donnees corrompues!" << std::endl;
        return { false, {} }; // Les données sont corrompues, on retourne faux
    }

	return { true, payload }; // Les données sont valides, on retourne vrai et les données sans le CRC

}


//===================================================================
// Network Driver Physical layer implementation
//===================================================================
LinkLayerLow::LinkLayerLow(NetworkDriver* driver, const Configuration& config)
    : m_driver(driver)
    , m_sendingBuffer(config.get(Configuration::LINK_LAYER_LOW_SENDING_BUFFER_SIZE))
    , m_receivingBuffer(config.get(Configuration::LINK_LAYER_LOW_RECEIVING_BUFFER_SIZE))
    , m_stopReceiving(true)
    , m_stopSending(true)
{
    m_encoderDecoder = DataEncoderDecoder::CreateEncoderDecoder(config);
}

LinkLayerLow::~LinkLayerLow()
{
    stop();
    m_driver = nullptr;
}

void LinkLayerLow::start()
{
    stop();

    start_receiving();
    start_sending();
}

void LinkLayerLow::stop()
{
    stop_receiving();
    stop_sending();
}

bool LinkLayerLow::dataReceived() const
{
    return m_receivingBuffer.canRead<DynamicDataBuffer>();
}

DynamicDataBuffer LinkLayerLow::encode(const DynamicDataBuffer& data) const
{
    return m_encoderDecoder->encode(data);
}

std::pair<bool, DynamicDataBuffer> LinkLayerLow::decode(const DynamicDataBuffer& data) const
{
    return m_encoderDecoder->decode(data);
}

void LinkLayerLow::start_receiving()
{
    m_stopReceiving = false;
    m_receivingThread = std::thread(&LinkLayerLow::receiving, this);
}

void LinkLayerLow::stop_receiving()
{
    m_stopReceiving = true;
    if (m_receivingThread.joinable())
    {
        m_receivingThread.join();
    }
}

void LinkLayerLow::start_sending()
{
    m_stopSending = false;
    m_sendingThread = std::thread(&LinkLayerLow::sending, this);
}

void LinkLayerLow::stop_sending()
{
    m_stopSending = true;
    if (m_sendingThread.joinable())
    {
        m_sendingThread.join();
    }
}


void LinkLayerLow::receiving()
{
    while (!m_stopReceiving)
    {
        if (dataReceived())
        {
            DynamicDataBuffer data = m_receivingBuffer.pop<DynamicDataBuffer>();
            std::pair<bool, DynamicDataBuffer> dataBuffer = decode(data);
            if (dataBuffer.first) // Les donnees recues sont correctes et peuvent etre utilisees
            {
                Frame frame = Buffering::unpack<Frame>(dataBuffer.second);
                m_driver->getLinkLayer().receiveData(frame);
            }
            else
            {
                // Les donnees recues sont corrompues et doivent etre delaissees
                Logger log(std::cout);
                log << m_driver->getMACAddress() << " : Corrupted data received" << std::endl;
            }
        }
    }
}

void LinkLayerLow::sending()
{
    while (!m_stopSending)
    {
        if (m_driver->getLinkLayer().dataReady())
        {
            Frame dataFrame = m_driver->getLinkLayer().getNextData();
            DynamicDataBuffer buffer = encode(Buffering::pack<Frame>(dataFrame));
            sendData(buffer);
        }
    }
}

void LinkLayerLow::receiveData(const DynamicDataBuffer& data)
{
    // Si le buffer est plein, on fait juste oublier les octets recus du cable
    // Sinon, on ajoute les octets au buffer
    if (m_receivingBuffer.canWrite<DynamicDataBuffer>(data))
    {
        m_receivingBuffer.push(data);
    }
    else
    {
        Logger log(std::cout);
        log << m_driver->getMACAddress() << " : Physical reception buffer full... data discarded" << std::endl;
    }
}

void LinkLayerLow::sendData(DynamicDataBuffer data)
{
    // Envoit une suite d'octet sur le cable connecte
    m_driver->sendToCard(data);
}